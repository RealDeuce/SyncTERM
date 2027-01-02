/* Atari raster policy; independent of the shared graphics wire parser.
 * US TOS 1.04 lines, polygons, rectangles, caps, arrows and markers. */
/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdlib.h>

#include "cterm.h"
#include "cterm_igs.h"
#include "cterm_igs_fonts.h"
#include "cterm_igs_patterns.h"
#include "cterm_igs_trig.h"
#include "io_error.h"

enum {
	CURVE_STEPS_MIN         = 32,
	CURVE_STEPS_MAX         = 128,
	FILLED_CURVE_POINTS_MAX = CURVE_STEPS_MAX + 2
};

struct point {
	int x, y;
};

struct marker_component {
	unsigned     count;
	struct point points[5];
};

static const struct {
	unsigned                count;
	struct marker_component components[3];
} markers[] = {
    {1, {{2, {{0, 0}, {0, 0}}}}                                                   },
    {2, {{2, {{0, -3}, {0, 3}}}, {2, {{-4, 0}, {4, 0}}}}                          },
    {3, {{2, {{0, -3}, {0, 3}}}, {2, {{3, 2}, {-3, -2}}}, {2, {{3, -2}, {-3, 2}}}}},
    {1, {{5, {{-4, -3}, {4, -3}, {4, 3}, {-4, 3}, {-4, -3}}}}                     },
    {2, {{2, {{-4, -3}, {4, 3}}}, {2, {{-4, 3}, {4, -3}}}}                        },
    {1, {{5, {{-4, 0}, {0, -3}, {4, 0}, {0, 3}, {-4, 0}}}}                        },
};

static unsigned
outcode(const struct cterm_igs *igs, struct point p)
{
	return (p.x < igs->clip_x1      ? 1u
	           : p.x > igs->clip_x2 ? 2u
	                                : 0u)
	       | (p.y < igs->clip_y1    ? 4u
	           : p.y > igs->clip_y2 ? 8u
	                                : 0u);
}

static int
clip_ratio(int a, int b, int divisor)
{
	int64_t product  = (int64_t)a * b;
	int64_t quotient = product / divisor, remainder = product % divisor;
	/* Native SMUL_DIV negates a packed remainder/quotient. The nonzero
	 * low word borrows one from a negative remainder's magnitude. Preserve
	 * that bounded rounding rule without word overflow or CPU exceptions. */
	int64_t magnitude = remainder < 0 ? -remainder : remainder;
	if (remainder < 0 && quotient != 0)
		--magnitude;
	if (2 * magnitude >= abs(divisor))
		quotient += (product < 0) != (divisor < 0) ? -1 : 1;
	return (int)quotient;
}

static bool
clip_segment(const struct cterm_igs *igs, struct point *first, struct point *last)
{
	if (igs->clip_x1 > igs->clip_x2 || igs->clip_y1 > igs->clip_y2)
		return false;
	/* Wide coordinates avoid native wrapped deltas and cyclic raw-word
	 * clipping. The cap also makes malformed future clip state harmless. */
	for (unsigned pass = 0; pass < 16; ++pass) {
		unsigned a = outcode(igs, *first), b = outcode(igs, *last);
		if ((a | b) == 0)
			return true;
		if ((a & b) != 0)
			return false;
		unsigned     selected = a != 0 ? a : b;
		struct point p        = *first;
		int          dx = last->x - first->x, dy = last->y - first->y;
		if (selected & 3) {
			if (dx == 0)
				return false;
			p.x = selected & 1 ? igs->clip_x1 : igs->clip_x2;
			p.y += clip_ratio(dy, p.x - first->x, dx);
		}
		else {
			if (dy == 0)
				return false;
			p.y = selected & 4 ? igs->clip_y1 : igs->clip_y2;
			p.x += clip_ratio(dx, p.y - first->y, dy);
		}
		*(a != 0 ? first : last) = p;
	}
	return false;
}

struct raster {
	struct cterm_igs             *igs;
	const struct st_pixel_buffer *pixels;
	int                           width, height;
	unsigned                      mode, foreground, plane_mask, phase_mask;
	uint16_t                      mask;
	bool                          last_line;
	bool                          touched;
	int                           left, top, right, bottom;
};

static void
plot(struct raster *raster, struct point p, bool pattern)
{
	if ((!pattern && (raster->mode == 2 || raster->mode == 3)) || (pattern && raster->mode == 4))
		return;
	if (p.x < 0 || p.y < 0 || p.x >= raster->width || p.y >= raster->height)
		return;
	if (!raster->touched) {
		raster->left = raster->right = p.x;
		raster->top = raster->bottom = p.y;
		raster->touched              = true;
	}
	else {
		if (p.x < raster->left)
			raster->left = p.x;
		if (p.x > raster->right)
			raster->right = p.x;
		if (p.y < raster->top)
			raster->top = p.y;
		if (p.y > raster->bottom)
			raster->bottom = p.y;
	}
	size_t    offset   = (size_t)p.y * raster->pixels->width + (unsigned)p.x;
	uint32_t *phases[] = {raster->pixels->primary, raster->pixels->alternate};
	if (!raster->phase_mask && raster->mode != 3 && raster->pixels->fast_blink)
		st_pixel_set_bit(raster->pixels->fast_blink, offset, false);
	for (unsigned phase = 0; phase < 2; ++phase) {
		if (raster->phase_mask != 0 && !(raster->phase_mask & (1u << phase)))
			continue;
		if (raster->mode == 3) {
			uint32_t old = phases[phase][offset];
			/* Only IGS indices have native plane bits. Host UI pixels are
			 * outside the writable canvas; preserve any foreign pixels. */
			if (old >= CTERM_IGS_PALETTE_FIRST && old < CTERM_IGS_PALETTE_FIRST + 16)
				phases[phase][offset] = CTERM_IGS_PALETTE_FIRST
				                        + ((old - CTERM_IGS_PALETTE_FIRST) ^ raster->plane_mask);
		}
		else {
			phases[phase][offset] =
			    CTERM_IGS_PALETTE_FIRST + (raster->mode == 1 && !pattern ? 0 : raster->foreground);
			st_pixel_set_bit(phase ? raster->pixels->alternate_foreground : raster->pixels->primary_foreground,
			    offset, false);
		}
	}
}

static void
pattern_segment(struct raster *raster, struct point first, struct point last, bool final)
{
	bool     horizontal = first.y == last.y;
	uint16_t mask       = raster->mask;
	bool     omit       = raster->mode == 3 && !final;
	if (first.y == last.y && omit && first.x != last.x)
		last.x += first.x < last.x ? -1 : 1;
	/* Horizontal spans and sloped lines are ordered by X. Vertical lines
	 * retain their original Y direction, including XOR endpoint ownership. */
	if (first.x > last.x) {
		struct point swap = first;
		first             = last;
		last              = swap;
	}
	int  dx = last.x - first.x, dy = abs(last.y - first.y);
	int  step_y  = first.y <= last.y ? 1 : -1;
	bool x_major = dx >= dy;
	int  major = x_major ? dx : dy, minor = x_major ? dy : dx;
	int  error = 2 * minor - major;
	int  count = major + 1 - (omit && first.y != last.y ? 1 : 0);
	for (int i = 0; i < count; ++i) {
		unsigned phase = horizontal ? (unsigned)first.x & 15 : (unsigned)i & 15;
		plot(raster, first, (mask & (0x8000u >> phase)) != 0);
		if (error >= 0) {
			if (x_major)
				first.y += step_y;
			else
				++first.x;
			error -= 2 * major;
		}
		if (x_major)
			++first.x;
		else
			first.y += step_y;
		error += 2 * minor;
	}
	unsigned rotation = (unsigned)count & 15;
	if (rotation != 0)
		raster->mask = (uint16_t)((unsigned)mask << rotation | mask >> (16 - rotation));
}

typedef int raster_draw_fn(struct raster *, const void *);

struct raster_edit {
	struct raster   raster;
	raster_draw_fn *draw;
	const void     *arguments;
};

static int
edit_pixels(void *context, const struct st_pixel_buffer *pixels, struct st_console_rect *changed)
{
	struct raster_edit *edit = context;
	struct raster      *r    = &edit->raster;
	if ((unsigned)r->width > pixels->width || (unsigned)r->height > pixels->height)
		return IO_ERROR_OUT_OF_RANGE;
	r->pixels  = pixels;
	int status = edit->draw(r, edit->arguments);
	r->pixels  = NULL;
	if (r->touched)
		*changed = (struct st_console_rect) {(unsigned)r->left, (unsigned)r->top,
		    (unsigned)(r->right - r->left + 1), (unsigned)(r->bottom - r->top + 1)};
	return status;
}

static int
draw_on_screen(struct cterm_igs *igs, int pen, raster_draw_fn *draw, const void *arguments)
{
	int                height = igs->terminal->height * (igs->resolution == 2 ? 16 : 8);
	struct raster_edit edit   = {
	    .raster    = {.igs = igs,
			  .width      = (int)igs->width,
			  .height     = height,
			  .mode       = (unsigned)igs->attributes.writing_mode,
			  .foreground = cterm_igs_physical_pen(igs, pen),
			  .plane_mask = cterm_igs_plane_mask(igs->resolution),
			  .last_line  = igs->last_line,
			  .mask       = 0xffff},
	    .draw      = draw,
	    .arguments = arguments,
	};
	int status = st_console_modify_pixels(igs->terminal->screen.console, edit_pixels, &edit);
	if (status == 0)
		igs->last_line = edit.raster.last_line;
	return status;
}

/* Canonical workstation patterns have row masks 0/3/7/15, so the native
 * rectangle's sequential row loop is equivalent to absolute Y anchoring.
 * IGS uploads only the single-plane sixteen-row user pattern. */
static int
fill_pattern(const struct cterm_igs *igs, const uint16_t **rows, unsigned *mask)
{
	static const uint16_t plain[]  = {0, 0xffff};
	int                   interior = igs->attributes.fill_interior, index = igs->attributes.fill_index;
	*mask = 0;
	switch (interior) {
		case 0:
		case 1:
			*rows = &plain[interior];
			break;
		case 2:
			if (index < 1 || index > 24)
				return IO_ERROR_INVALID_ARGUMENT;
			if (index <= 8) {
				*rows = fill_dither[index - 1];
				*mask = 3;
			}
			else {
				*rows = fill_oempat[index - 9];
				*mask = 7;
			}
			break;
		case 3:
			if (index < 1 || index > 12)
				return IO_ERROR_INVALID_ARGUMENT;
			if (index <= 6) {
				*rows = fill_hatch0[index - 1];
				*mask = 7;
			}
			else {
				*rows = fill_hatch1[index - 7];
				*mask = 15;
			}
			break;
		case 4:
			*rows = igs->attributes.user_fill;
			*mask = 15;
			break;
		default:
			return IO_ERROR_INVALID_ARGUMENT;
	}
	return 0;
}

/* F uses the stored bounds independently of the ordinary clipping enable.
 * Each blink phase probes its own live indices; writes publish together. */
struct flood_run {
	int y, left, right;
};

struct flood {
	struct raster    *raster;
	const uint16_t   *rows;
	unsigned          row_mask, phase;
	int               xmin, ymin, xmax, ymax, status;
	uint32_t          search;
	struct flood_run *queue;
	size_t            top, pointer, capacity;
};

enum {
	FLOOD_DOWN  = 0x8000,
	FLOOD_EMPTY = -1
};

static uint32_t
flood_pixel(const struct flood *fill, int x, int y)
{
	const struct raster *r      = fill->raster;
	const uint32_t      *pixels = fill->phase ? r->pixels->alternate : r->pixels->primary;
	return pixels[(size_t)y * r->pixels->width + (unsigned)x];
}

static bool
flood_endpoints(struct flood *fill, int x, int y, int *left, int *right)
{
	y &= 0x7fff;
	/* Reject unsafe host probes, including the original one-pixel guard
	 * reads. Rejected calls retain their output endpoints for repair loops. */
	if (y < fill->ymin || y > fill->ymax || x < fill->xmin || x > fill->xmax)
		return false;
	uint32_t target = flood_pixel(fill, x, y);
	int      a = x, b = x;
	while (b < fill->xmax && flood_pixel(fill, b + 1, y) == target)
		++b;
	while (a > fill->xmin && flood_pixel(fill, a - 1, y) == target)
		--a;
	*left  = a;
	*right = b;
	return target == fill->search;
}

static void
flood_span(struct flood *fill, int left, int right, int y)
{
	uint16_t bits = fill->rows[(unsigned)y & fill->row_mask];
	for (int x = left; x <= right; ++x)
		plot(fill->raster, (struct point) {x, y}, (bits & (0x8000u >> ((unsigned)x & 15))) != 0);
}

static void
flood_crunch(struct flood *fill)
{
	while (fill->top != 0 && fill->queue[fill->top - 1].y == FLOOD_EMPTY)
		--fill->top;
	if (fill->pointer >= fill->top)
		fill->pointer = 0;
	/* VDI103 installs retfalse. No foreign quit callback or keyboard poll
	 * is reachable from the IGS F command. */
}

static bool
flood_seed(struct flood *fill, int x, int y, int *left, int *right, bool *collision)
{
	*collision = false;
	if (fill->status != 0 || !flood_endpoints(fill, x, y, left, right))
		return false;
	y           = (int)((unsigned)y & 0xffff);
	size_t hole = fill->top;
	for (size_t i = 0; i < fill->top; ++i) {
		struct flood_run *run = &fill->queue[i];
		if (run->left == *left && run->y != FLOOD_EMPTY && (run->y ^ FLOOD_DOWN) == y) {
			flood_span(fill, *left, *right, y & 0x7fff);
			run->y = FLOOD_EMPTY;
			if (i + 1 == fill->top)
				flood_crunch(fill);
			*collision = true;
			return false;
		}
		if (run->y == FLOOD_EMPTY && hole == fill->top)
			hole = i;
	}
	if (hole == fill->top) {
		if (fill->top == fill->capacity) {
			if (fill->capacity > SIZE_MAX / 2 / sizeof(*fill->queue)) {
				fill->status = IO_ERROR_OUT_OF_MEMORY;
				return false;
			}
			size_t            capacity = fill->capacity * 2;
			struct flood_run *queue    = realloc(fill->queue, capacity * sizeof(*queue));
			if (queue == NULL) {
				fill->status = IO_ERROR_OUT_OF_MEMORY;
				return false;
			}
			fill->queue    = queue;
			fill->capacity = capacity;
		}
		++fill->top;
	}
	fill->queue[hole] = (struct flood_run) {y, *left, *right};
	return true;
}

static int
flood_phase(struct flood *fill, int x, int y)
{
	fill->search = flood_pixel(fill, x, y);
	if (fill->search < CTERM_IGS_PALETTE_FIRST
	    || fill->search > CTERM_IGS_PALETTE_FIRST + fill->raster->plane_mask)
		return 0;
	fill->raster->phase_mask = 1u << fill->phase;
	int  oldleft = 0, oldright = 0, newleft = 0, newright = 0, xleft = 0, xright = 0;
	int  oldy = y;
	bool got = flood_endpoints(fill, x, y, &oldleft, &oldright), collision = false;
	fill->pointer  = 0;
	fill->top      = 1;
	fill->queue[0] = (struct flood_run) {y | FLOOD_DOWN, oldleft, oldright};
	if (!got)
		return 0;
	bool first = true;
	while (fill->status == 0) {
		if (!first) {
			while (fill->queue[fill->pointer].y == FLOOD_EMPTY) {
				if (++fill->pointer == fill->top)
					fill->pointer = 0;
			}
			struct flood_run run           = fill->queue[fill->pointer];
			fill->queue[fill->pointer++].y = FLOOD_EMPTY;
			oldy                           = run.y;
			oldleft                        = run.left;
			oldright                       = run.right;
			if (fill->pointer == fill->top)
				flood_crunch(fill);
			flood_span(fill, oldleft, oldright, oldy & 0x7fff);
		}
		first              = false;
		int direction      = oldy & FLOOD_DOWN ? 1 : -1;
		got                = flood_seed(fill, oldleft, oldy + direction, &newleft, &newright, &collision);
		int  leftdirection = direction, lefty = oldy;
		bool leftseed = got, leftcollision = collision;
		while (newleft < oldleft - 1 && (leftseed || leftcollision)) {
			xleft = oldleft;
			while (xleft > newleft) {
				--xleft;
				leftseed =
				    flood_seed(fill, xleft, lefty ^ FLOOD_DOWN, &xleft, &xright, &leftcollision);
			}
			oldleft = newleft;
			if (xleft < newleft - 1 && (leftseed || leftcollision)) {
				newleft = xleft;
				lefty += leftdirection;
				leftdirection = -leftdirection;
				lefty ^= FLOOD_DOWN;
			}
		}
		while (newright < oldright) {
			++newright;
			got = flood_seed(fill, newright, oldy + direction, &xleft, &newright, &collision);
		}
		while (newright > oldright + 1 && (got || collision)) {
			xright = oldright;
			while (xright < newright) {
				++xright;
				got = flood_seed(fill, xright, oldy ^ FLOOD_DOWN, &xleft, &xright, &collision);
			}
			oldright = newright;
			if (xright > newright + 1 && (got || collision)) {
				newright = xright;
				oldy += direction;
				direction = -direction;
				oldy ^= FLOOD_DOWN;
			}
		}
		if (fill->top == 0)
			break;
	}
	return fill->status;
}

static int
draw_flood(struct raster *raster, const void *context)
{
	const struct point *seed = context;
	int                 x = seed->x, y = seed->y;
	struct cterm_igs   *igs  = raster->igs;
	int                 left = igs->clip_x1, top = igs->clip_y1, right = igs->clip_x2, bottom = igs->clip_y2;
	if (left < 0)
		left = 0;
	if (top < 0)
		top = 0;
	if (right >= raster->width)
		right = raster->width - 1;
	if (bottom >= raster->height)
		bottom = raster->height - 1;
	if (x < left || x > right || y < top || y > bottom)
		return 0;
	const uint16_t *rows;
	unsigned        row_mask;
	int             status = fill_pattern(igs, &rows, &row_mask);
	if (status != 0)
		return status;
	struct flood fill = {.raster = raster,
	    .rows                    = rows,
	    .row_mask                = row_mask,
	    .xmin                    = left,
	    .ymin                    = top,
	    .xmax                    = right,
	    .ymax                    = bottom,
	    .capacity                = 16};
	fill.queue        = malloc(fill.capacity * sizeof(*fill.queue));
	if (fill.queue == NULL)
		status = IO_ERROR_OUT_OF_MEMORY;
	for (unsigned phase = 0; status == 0 && phase < 2; ++phase) {
		fill.phase = phase;
		status     = flood_phase(&fill, x, y);
	}
	free(fill.queue);
	if (status == 0)
		raster->last_line = false;
	return status;
}

int
cterm_igs_flood(struct cterm_igs *igs, int x, int y)
{
	const struct point seed = {x, y};
	return draw_on_screen(igs, igs->attributes.fill_pen, draw_flood, &seed);
}

struct corners {
	int x1, y1, x2, y2;
};

static int
draw_rectangle(struct raster *raster, const void *context)
{
	const struct corners *box = context;
	int                   x1 = box->x1, y1 = box->y1, x2 = box->x2, y2 = box->y2;
	struct cterm_igs     *igs = raster->igs;
	const uint16_t       *rows;
	unsigned              mask;
	int                   status = fill_pattern(igs, &rows, &mask);
	if (status != 0)
		return status;
	if (x1 > x2) {
		int swap = x1;
		x1       = x2;
		x2       = swap;
	}
	if (y1 > y2) {
		int swap = y1;
		y1       = y2;
		y2       = swap;
	}
	if (igs->clipping) {
		if (igs->clip_x1 > igs->clip_x2 || igs->clip_y1 > igs->clip_y2)
			return 0;
		if (x1 < igs->clip_x1)
			x1 = igs->clip_x1;
		if (x2 > igs->clip_x2)
			x2 = igs->clip_x2;
		if (y1 < igs->clip_y1)
			y1 = igs->clip_y1;
		if (y2 > igs->clip_y2)
			y2 = igs->clip_y2;
	}
	/* Host canvas/status bounds restrict writes without re-anchoring rows or
	 * turning private corner ordering into an IGS Drawto-state mutation. */
	if (x1 < 0)
		x1 = 0;
	if (y1 < 0)
		y1 = 0;
	if (x2 >= raster->width)
		x2 = raster->width - 1;
	if (y2 >= raster->height)
		y2 = raster->height - 1;
	if (x1 > x2 || y1 > y2)
		return 0;
	for (int y = y1; y <= y2; ++y) {
		uint16_t bits = rows[(unsigned)y & mask];
		for (int x = x1; x <= x2; ++x)
			plot(raster, (struct point) {x, y}, (bits & (0x8000u >> ((unsigned)x & 15))) != 0);
	}
	return 0;
}

int
cterm_igs_rectangle(struct cterm_igs *igs, int x1, int y1, int x2, int y2)
{
	const struct corners box = {x1, y1, x2, y2};
	return draw_on_screen(igs, igs->attributes.fill_pen, draw_rectangle, &box);
}

static int
paint_marker(struct raster *raster, const void *context)
{
	const struct point *center = context;
	int                 x = center->x, y = center->y;
	struct cterm_igs   *igs   = raster->igs;
	int                 scale = igs->attributes.marker_height / 11;
	int                 type  = igs->attributes.marker_type - 1;
	if (type < 0 || type >= 6 || scale < 1 || scale > 8)
		return IO_ERROR_INVALID_ARGUMENT;
	raster->last_line = true;
	if (raster->mode == 4)
		return 0;
	for (unsigned c = 0; c < markers[type].count; ++c) {
		const struct marker_component *component = &markers[type].components[c];
		for (unsigned p = 1; p < component->count; ++p) {
			struct point first = {x + scale * component->points[p - 1].x,
			    y + scale * component->points[p - 1].y};
			struct point last  = {x + scale * component->points[p].x,
			    y + scale * component->points[p].y};
			/* v_pmarker always activates inherited clip bounds. It
			 * leaves the workstation's stored clip flag untouched. */
			if (clip_segment(igs, &first, &last))
				pattern_segment(raster, first, last, p + 1 == component->count);
		}
	}
	return 0;
}

static int
draw_marker(struct cterm_igs *igs, int x, int y)
{
	const struct point center = {x, y};
	return draw_on_screen(igs, igs->attributes.marker_pen, paint_marker, &center);
}

int
cterm_igs_pmarker(struct cterm_igs *igs, int x, int y)
{
	return draw_marker(igs, x, y);
}

int
cterm_igs_marker(struct cterm_igs *igs, int x, int y)
{
	int status = draw_marker(igs, x, y);
	/* P owns the remembered endpoint store; raw v_pmarker callers do not. */
	if (status == 0) {
		igs->draw_x = x;
		igs->draw_y = y;
	}
	return status;
}

static int
scatter_word(int value)
{
	unsigned word = (unsigned)value & 0xffffu;
	return word >= 32768 ? (int)word - 65536 : (int)word;
}

int
cterm_igs_scatter(struct cterm_igs *igs, int x, int y, int extent_x, int extent_y, int count)
{
	if (extent_x == 0 && extent_y == 0 && igs->resolution < 2) {
		igs->marker_cycle = igs->marker_cycle_restart = x;
		/* The serial setup branch bypasses even the cached-pen restore. */
		if (igs->script.active && igs->marker_pen_cache != 0)
			cterm_igs_set_marker_color(igs, igs->marker_pen_cache);
		return 0;
	}
	int status = 0;
	for (int n = 0; n < count; ++n) {
		int dx = (int)(cterm_igs_random(igs) & 255u);
		int dy = (int)(cterm_igs_random(igs) & 255u);
		for (unsigned attempt = 1;; ++attempt) {
			bool retry = false;
			if (dx > extent_x) {
				dx    = (int)(cterm_igs_random(igs) & 255u);
				retry = true;
			}
			if (dy > extent_y) {
				dy    = (int)(cterm_igs_random(igs) & 255u);
				retry = true;
			}
			/* The ninth pass still consumes rejected-coordinate samples,
			 * then forces BOTH coordinates to zero even if now acceptable. */
			if (attempt > 8) {
				dx = dy = 0;
				retry   = false;
			}
			if (!retry)
				break;
		}
		if (igs->marker_cycle != 0) {
			if (igs->resolution == 1) {
				igs->marker_cycle = scatter_word(igs->marker_cycle + 1);
				if (igs->marker_cycle > 3)
					igs->marker_cycle = igs->marker_cycle_restart;
			}
			if (igs->resolution == 0) {
				igs->marker_cycle = scatter_word(igs->marker_cycle + 1);
				if (igs->marker_cycle > 15)
					igs->marker_cycle = igs->marker_cycle_restart;
			}
			cterm_igs_set_marker_color(igs, igs->marker_cycle);
		}
		status = draw_marker(igs, scatter_word(x + dx), scatter_word(y + dy));
		if (status != 0)
			break;
	}
	if (igs->marker_pen_cache != 0)
		cterm_igs_set_marker_color(igs, igs->marker_pen_cache);
	return status;
}

static void
segment(struct raster *raster, struct point first, struct point last, bool force_clip)
{
	if ((force_clip || raster->igs->clipping) && !clip_segment(raster->igs, &first, &last))
		return;
	pattern_segment(raster, first, last, raster->last_line);
}

/* Canonical glyph masks are decoded at import. Geometry/effects use byte
 * masks; only stipple and underline patterns retain their native bit words. */
enum {
	TEXT_SIDE_MAX = 36
};

struct text_mask {
	unsigned width, height;
	uint8_t  pixels[TEXT_SIDE_MAX][TEXT_SIDE_MAX];
};

static void
text_skew(int *shifts, unsigned width, unsigned source_dot, unsigned destination_dot, uint16_t mask,
    unsigned height)
{
	unsigned end   = destination_dot + width;
	bool     multi = end > 16 && (end / 16 - 1 != 0 || source_dot + width >= 32 || width > 16);
	int      shift = 0;
	for (unsigned row = 0; row < height; ++row) {
		if (!multi && (mask & 0x8000))
			++shift;
		shifts[height - 1 - row] = shift;
		if (multi && !(mask & 0x8000))
			++shift;
		mask = (uint16_t)((unsigned)mask << 1 | mask >> 15);
	}
}

static void
text_glyph(struct raster *raster, const struct cterm_igs_font *font, unsigned style, unsigned angle, uint8_t code,
    int x, int y)
{
	unsigned factor = font->doubled ? 2 : 1;
	unsigned width = font->width * factor, height = font->height * factor;
	unsigned weight          = style & 1 ? (unsigned)font->thicken : 0;
	unsigned offsets         = style & 4 ? (unsigned)(font->left + font->right) : 0;
	unsigned outline         = (style & 16) != 0;
	unsigned estimated_width = width + offsets + 2 * outline, estimated_height = height + 2 * outline;
	if (angle == 900) {
		y -= (int)estimated_width;
		unsigned swap    = estimated_width;
		estimated_width  = estimated_height;
		estimated_height = swap;
	}
	else if (angle == 1800)
		x -= (int)estimated_width;
	else if (angle != 0) {
		unsigned swap    = estimated_width;
		estimated_width  = estimated_height;
		estimated_height = swap;
	}
	const struct cterm_igs *igs  = raster->igs;
	int                     xmin = INT16_MIN, ymin = INT16_MIN, xmax = INT16_MAX, ymax = INT16_MAX;
	if (igs->clipping) {
		xmin = igs->clip_x1;
		ymin = igs->clip_y1;
		xmax = igs->clip_x2;
		ymax = igs->clip_y2;
	}
	if (xmin > xmax || ymin > ymax || x > xmax || y > ymax || x + (int)estimated_width <= xmin
	    || y + (int)estimated_height <= ymin)
		return;
	bool partial =
	    x < xmin || y < ymin || x + (int)estimated_width - 1 > xmax || y + (int)estimated_height - 1 > ymax;
	bool             pre   = (style & 21) && (angle != 0 || outline || ((style & 4) && partial));
	struct text_mask base  = {.width = width, .height = height}, stage, shell;
	const uint8_t   *glyph = font->pixels + (size_t)code * font->width * font->height;
	for (unsigned row = 0; row < height; ++row)
		for (unsigned col = 0; col < width; ++col)
			base.pixels[row][col] = glyph[(row / factor) * font->width + col / factor];
	struct text_mask *image      = &base;
	unsigned          source_dot = font->doubled ? 0 : ((unsigned)code * font->width) % 16;
	if (pre) {
		stage                     = (struct text_mask) {.width = width + weight + offsets + 2 * outline,
		    .height                        = height + 2 * outline};
		int shifts[TEXT_SIDE_MAX] = {0};
		if (style & 4)
			text_skew(shifts, width + weight, source_dot, outline, font->skew, height);
		for (unsigned row = 0; row < height; ++row)
			for (unsigned col = 0; col < width + weight; ++col) {
				bool ink = false;
				for (unsigned n = 0; n <= weight; ++n)
					if (col >= n && col - n < width && base.pixels[row][col - n])
						ink = true;
				unsigned at = outline + (unsigned)shifts[row] + col;
				if (at < stage.width)
					stage.pixels[outline + row][at] = ink;
			}
		image = &stage;
		if (outline) {
			shell = (struct text_mask) {.width = stage.width, .height = stage.height};
			for (unsigned row = 0; row < stage.height; ++row)
				for (unsigned col = 0; col < stage.width; ++col) {
					if (stage.pixels[row][col])
						continue;
					for (int dy = -1; dy <= 1; ++dy)
						for (int dx = -1; dx <= 1; ++dx) {
							int a = (int)row + dy, b = (int)col + dx;
							if (a >= 0 && a < (int)stage.height && b >= 0
							    && b < (int)stage.width && stage.pixels[a][b])
								shell.pixels[row][col] = 1;
						}
				}
			image = &shell;
		}
	}
	if (angle != 0) {
		struct text_mask *rotated = image == &base ? &stage : &base;
		*rotated = (struct text_mask) {.width = angle == 1800 ? image->width : image->height,
		    .height                           = angle == 1800 ? image->height : image->width};
		for (unsigned row = 0; row < image->height; ++row)
			for (unsigned col = 0; col < image->width; ++col) {
				unsigned a            = angle == 900    ? image->width - 1 - col
				                        : angle == 1800 ? image->height - 1 - row
				                                        : col;
				unsigned b            = angle == 900    ? row
				                        : angle == 1800 ? image->width - 1 - col
				                                        : image->height - 1 - row;
				rotated->pixels[a][b] = image->pixels[row][col];
			}
		image = rotated;
	}
	int left = x < xmin ? xmin : x, top = y < ymin ? ymin : y;
	int right = x + (int)image->width - 1, bottom = y + (int)image->height - 1;
	if (right > xmax)
		right = xmax;
	if (bottom > ymax)
		bottom = ymax;
	if (left > right || top > bottom)
		return;
	unsigned visible = (unsigned)(right - left + 1), rows = (unsigned)(bottom - top + 1);
	unsigned sx = (unsigned)(left - x), sy = (unsigned)(top - y);
	int      shifts[TEXT_SIDE_MAX] = {0};
	if ((style & 4) && !pre)
		text_skew(shifts, visible, (source_dot + sx) % 16, (unsigned)left & 15, font->skew, rows);
	for (unsigned row = 0; row < rows; ++row) {
		unsigned rotation = (rows - 1 - row) % 16;
		uint16_t light =
		    rotation == 0
		        ? font->lighten
		        : (uint16_t)((unsigned)font->lighten << rotation | font->lighten >> (16 - rotation));
		for (unsigned col = 0; col < visible; ++col) {
			bool ink = false;
			if (pre || angle != 0)
				ink = image->pixels[sy + row][sx + col] != 0;
			else
				for (unsigned n = 0; n <= weight; ++n)
					if (col >= n && (int)(col - n) < (int)visible - (int)weight
					    && sx + col - n < image->width
					    && image->pixels[sy + row][sx + col - n])
						ink = true;
			int px = left + shifts[row] + (int)col, py = top + (int)row;
			if (style & 2)
				ink = ink && (light & (0x8000u >> ((unsigned)px & 15)));
			plot(raster, (struct point) {px, py}, ink);
		}
	}
}

struct graphic_text {
	int            x, y;
	const uint8_t *bytes;
	size_t         size;
};

static int
draw_text(struct raster *raster, const void *context)
{
	const struct graphic_text         *text = context;
	int                                x = text->x, y = text->y;
	struct cterm_igs                  *igs = raster->igs;
	const struct cterm_igs_attributes *a   = &igs->attributes;
	if (a->text_face != 1)
		return IO_ERROR_NOT_SUPPORTED;
	int angle = (a->text_rotation % 3600 + 3600) % 3600;
	if (angle % 900 != 0 || a->text_align_h < 0 || a->text_align_h > 2 || a->text_align_v < 0
	    || a->text_align_v > 5 || a->writing_mode < 1 || a->writing_mode > 4)
		return IO_ERROR_INVALID_ARGUMENT;
	const struct cterm_igs_font *font  = cterm_igs_font_for_points(a->text_points);
	unsigned                     style = (unsigned)a->text_effects & 31;
	int outline = (style & 16) != 0, left = style & 4 ? font->left : 0, right = style & 4 ? font->right : 0;
	int advance = font->cell_width + 2 * outline;
	int width   = (int)text->size * advance + left + right;
	int delh    = a->text_align_h == 1 ? width / 2 - outline : a->text_align_h == 2 ? width - 2 * outline : 0;
	int delv;
	switch (a->text_align_v) {
		case 0:
			delv = font->top;
			delh += left;
			break;
		case 1:
			delv = font->top - font->half;
			delh += font->half * right / font->top;
			break;
		case 2:
			delv = font->top - font->ascent;
			delh += font->ascent * right / font->top;
			break;
		case 3:
			delv = font->top + font->bottom;
			break;
		case 4:
			delv = font->top + font->descent;
			delh += font->descent * left / font->bottom;
			break;
		default:
			delv = 0;
			delh += left + right;
			break;
	}
	struct point destination;
	switch (angle) {
		case 0:
			destination = (struct point) {x - delh - outline, y - delv - outline};
			break;
		case 900:
			destination = (struct point) {x - delv - outline, y + delh + outline + 1};
			break;
		case 1800:
			destination = (struct point) {x + delh + outline + 1,
			    y - (font->top + font->bottom - delv) - outline};
			break;
		default:
			destination =
			    (struct point) {x - (font->top + font->bottom - delv) - outline, y - delh - outline};
			break;
	}
	int          ulin = font->bottom <= font->underline ? (font->doubled ? -1 : 0) : 1;
	struct point start, step;
	switch (angle) {
		case 0:
			start = (struct point) {destination.x, destination.y + font->top + font->underline + ulin};
			step  = (struct point) {0, 1};
			break;
		case 900:
			start = (struct point) {destination.x + font->top + font->underline + ulin, destination.y};
			step  = (struct point) {1, 0};
			break;
		case 1800:
			start = (struct point) {destination.x,
			    destination.y + font->bottom - (font->underline + ulin)};
			step  = (struct point) {0, -1};
			break;
		default:
			start = (struct point) {destination.x + font->bottom - (font->underline + ulin),
			    destination.y};
			step  = (struct point) {-1, 0};
			break;
	}
	for (size_t i = 0; i < text->size; ++i) {
		text_glyph(raster, font, style, (unsigned)angle, text->bytes[i], destination.x, destination.y);
		if (angle == 0)
			destination.x += advance;
		else if (angle == 900)
			destination.y -= advance;
		else if (angle == 1800)
			destination.x -= advance;
		else
			destination.y += advance;
	}
	if (style & 8) {
		struct point end = angle % 1800 == 0 ? (struct point) {destination.x, start.y}
		                                     : (struct point) {start.x, destination.y};
		raster->mask     = style & 2 ? font->lighten : 0xffff;
		for (int row = 0; row < font->underline; ++row) {
			segment(raster, start, end, false);
			start.x += step.x;
			end.x += step.x;
			start.y += step.y;
			end.y += step.y;
			/* Native underline uses arithmetic shift, then ORs the old bit0. */
			raster->mask = (uint16_t)((raster->mask >> 1) | (raster->mask & 0x8000)
			                          | ((raster->mask & 1u) << 15));
		}
	}
	return 0;
}

int
cterm_igs_graphic_text(struct cterm_igs *igs, int x, int y, const uint8_t *bytes, size_t size)
{
	if (size == 0)
		return 0;
	if (bytes == NULL || size > 128)
		return IO_ERROR_INVALID_ARGUMENT;
	const struct graphic_text text = {x, y, bytes, size};
	return draw_on_screen(igs, igs->attributes.text_pen, draw_text, &text);
}

/* Native patterned spans and optional solid border. Pies append a center
 * after up to 129 curve points, including the explicit final point. */
static void
fill_polygon(struct raster *raster, const struct point *points, unsigned count, const uint16_t *rows,
    unsigned row_mask, bool perimeter)
{
	int low = points[0].y, high = low;
	raster->last_line = false;
	for (unsigned i = 1; i < count; ++i) {
		if (points[i].y < low)
			low = points[i].y;
		if (points[i].y > high)
			high = points[i].y;
	}
	const struct cterm_igs *igs = raster->igs;
	if (igs->clipping) {
		if (igs->clip_x1 > igs->clip_x2 || igs->clip_y1 > igs->clip_y2)
			return;
		if (low < igs->clip_y1) {
			if (high < igs->clip_y1)
				return;
			low = igs->clip_y1 - 1;
		}
		if (high > igs->clip_y2) {
			if (low > igs->clip_y2)
				return;
			high = igs->clip_y2;
		}
	}
	int first = high, limit = low;
	if (first >= raster->height)
		first = raster->height - 1;
	if (limit < -1)
		limit = -1;
	for (int y = first; y > limit; --y) {
		int      intersections[FILLED_CURVE_POINTS_MAX];
		unsigned found = 0;
		for (unsigned i = 0; i < count; ++i) {
			struct point a = points[i], b = points[(i + 1) % count];
			if (!((a.y <= y && y < b.y) || (b.y <= y && y < a.y)))
				continue;
			int64_t  q = (INT64_C(2) * (b.x - a.x) * (y - a.y)) / (b.y - a.y);
			int      x = a.x + (int)(q < 0 ? -((-q + 1) / 2) : (q + 1) / 2);
			unsigned j = found++;
			while (j != 0 && intersections[j - 1] > x) {
				intersections[j] = intersections[j - 1];
				--j;
			}
			intersections[j] = x;
		}
		for (unsigned i = 1; i < found; i += 2) {
			int left = intersections[i - 1], right = intersections[i];
			if (igs->clipping) {
				if (left < igs->clip_x1)
					left = igs->clip_x1;
				if (right > igs->clip_x2)
					right = igs->clip_x2;
			}
			if (left < 0)
				left = 0;
			if (right >= raster->width)
				right = raster->width - 1;
			uint16_t bits = rows[(unsigned)y & row_mask];
			for (int x = left; x <= right; ++x)
				plot(raster, (struct point) {x, y}, (bits & (0x8000u >> ((unsigned)x & 15))) != 0);
		}
	}
	if (!perimeter)
		return;
	raster->mask = 0xffff;
	for (unsigned i = 0; i < count; ++i) {
		raster->last_line = i + 1 == count;
		segment(raster, points[i], points[(i + 1) % count], false);
	}
}

/* Wide shafts and arrowheads temporarily select solid fill/perimeter. */
static void
polygon(struct raster *raster, const struct point *points, unsigned count)
{
	static const uint16_t solid = 0xffff;
	fill_polygon(raster, points, count, &solid, 0, true);
}

/* Preserve native interpolation on periodic angles without signed-word
 * overflow or indexing the foreign ROM before its actual sine table. */
static int
curve_sine(int angle)
{
	angle %= 3600;
	if (angle < 0)
		angle += 3600;
	unsigned quadrant = (unsigned)angle / 900;
	if (quadrant == 1)
		angle = 1800 - angle;
	else if (quadrant == 2)
		angle -= 1800;
	else if (quadrant == 3)
		angle = 3600 - angle;
	unsigned index = (unsigned)angle / 10, remainder = (unsigned)angle % 10;
	int      value = curve_sine_table[index];
	if (remainder != 0)
		value += ((int)curve_sine_table[index + 1] - value) * (int)remainder / 10;
	return quadrant > 1 ? -value : value;
}

static bool
curve_rejected(const struct cterm_igs *igs, int x, int y, int radius, int yr)
{
	/* Keep native signed-radius predicates, widening sums so coordinates
	 * cannot become accidental wrapped rejection or foreign addresses. */
	return igs->clipping
	       && (x + radius < igs->clip_x1 || x - radius > igs->clip_x2 || y + yr < igs->clip_y1
	           || y - yr > igs->clip_y2);
}

static unsigned
curve_points(struct point *points, int x, int y, int radius, int yr, int begin, int end, int delta)
{
	int      maximum = radius > yr ? radius : yr;
	unsigned steps   = maximum / 4 < CURVE_STEPS_MIN   ? CURVE_STEPS_MIN
	                   : maximum / 4 > CURVE_STEPS_MAX ? CURVE_STEPS_MAX
	                                                   : (unsigned)(maximum / 4);
	for (unsigned i = 0; i <= steps; ++i) {
		int angle = i == steps ? end : begin + clip_ratio(delta, (int)i, (int)steps);
		/* The native divisor32767 comparison never increments a quotient;
		 * use signed truncation, keeping safe coordinates wider than a word. */
		points[i] = (struct point) {x + curve_sine(angle + 900) * radius / 32767,
		    y - curve_sine(angle) * yr / 32767};
	}
	return steps + 1;
}

struct polygon_path {
	const struct point *points;
	unsigned            count;
};

static int
draw_polygon(struct raster *raster, const void *context)
{
	const struct polygon_path *path = context;
	const uint16_t            *rows;
	unsigned                   row_mask;
	int                        status = fill_pattern(raster->igs, &rows, &row_mask);
	if (status == 0)
		fill_polygon(raster, path->points, path->count, rows, row_mask,
		    raster->igs->attributes.fill_perimeter);
	return status;
}

static int
patterned_polygon(struct cterm_igs *igs, const struct point *points, unsigned count)
{
	const struct polygon_path path = {points, count};
	return draw_on_screen(igs, igs->attributes.fill_pen, draw_polygon, &path);
}

int
cterm_igs_polygon(struct cterm_igs *igs, const int *coordinates, size_t count)
{
	if (coordinates == NULL || count == 0 || count > CTERM_IGS_MAX_POINTS)
		return IO_ERROR_INVALID_ARGUMENT;
	/* Closure stays private: even an already closed input retains its final
	 * zero-length edge, and a 128-point input needs no extra source slot. */
	struct point points[CTERM_IGS_MAX_POINTS];
	for (size_t i = 0; i < count; ++i)
		points[i] = (struct point) {coordinates[2 * i], coordinates[2 * i + 1]};
	return patterned_polygon(igs, points, (unsigned)count);
}

static int
filled_curve(struct cterm_igs *igs, int x, int y, int radius, int yr, int begin, int end, int delta, bool pie)
{
	if (curve_rejected(igs, x, y, radius, yr))
		return 0;
	struct point points[FILLED_CURVE_POINTS_MAX];
	unsigned     count = curve_points(points, x, y, radius, yr, begin, end, delta);
	if (pie)
		points[count++] = (struct point) {x, y};
	return patterned_polygon(igs, points, count);
}

int
cterm_igs_circle(struct cterm_igs *igs, int x, int y, int radius)
{
	int xs = igs->resolution == 0 ? 338 : igs->resolution == 1 ? 169 : 372;
	return filled_curve(igs, x, y, radius, clip_ratio(radius, xs, 372), 0, 3600, 3600, false);
}

int
cterm_igs_ellipse(struct cterm_igs *igs, int x, int y, int x_radius, int y_radius)
{
	/* IGS opens its workstation in raster-coordinate transformation2.
	 * GDP5's full interior sweep ends with an explicit angle0 point. */
	return filled_curve(igs, x, y, x_radius, y_radius, 0, 0, 3600, false);
}

static int
pie_curve(struct cterm_igs *igs, int x, int y, int radius, int yr, int begin_degrees, int end_degrees)
{
	int begin = begin_degrees * 10, end = end_degrees * 10, delta = end - begin;
	if (delta < 0)
		delta += 3600;
	return filled_curve(igs, x, y, radius, yr, begin, end, delta, true);
}

int
cterm_igs_pie(struct cterm_igs *igs, int x, int y, int radius, int begin_degrees, int end_degrees)
{
	int xs = igs->resolution == 0 ? 338 : igs->resolution == 1 ? 169 : 372;
	return pie_curve(igs, x, y, radius, clip_ratio(radius, xs, 372), begin_degrees, end_degrees);
}

int
cterm_igs_ellpie(struct cterm_igs *igs, int x, int y, int x_radius, int y_radius, int begin_degrees,
    int end_degrees)
{
	/* IGS opens a raster-coordinate workstation; preserve both radii. */
	return pie_curve(igs, x, y, x_radius, y_radius, begin_degrees, end_degrees);
}

/* Corners arrive ordered; build native GDP8/9's private, closed 21-point path. */
static void
rounded_points(const struct cterm_igs *igs, int x1, int y1, int x2, int y2, struct point points[21])
{
	/* These are the native interpolated trig results for 675/450/225.
	 * Divisor32767's signed-word remainder comparison never rounds up;
	 * all products here are nonnegative and safely bounded by radius9. */
	int xr = (int)(igs->width - 1) / 64;
	if (xr > (x2 - x1) / 2)
		xr = (x2 - x1) / 2;
	int xs = igs->resolution == 0 ? 338 : igs->resolution == 1 ? 169 : 372;
	int yr = clip_ratio(xr, xs, 372);
	if (yr > (y2 - y1) / 2)
		yr = (y2 - y1) / 2;
	struct point quarter[5] = {
	    {0,  yr},
            {0,  0 },
            {0,  0 },
            {0,  0 },
            {xr, 0 }
        };
	for (unsigned i = 0; i < 3; ++i) {
		int angle = 675 - 225 * (int)i;
		quarter[i + 1] =
		    (struct point) {curve_sine(angle + 900) * xr / 32767, curve_sine(angle) * yr / 32767};
	}
	for (unsigned i = 0; i < 5; ++i) {
		struct point q = quarter[i], reverse = quarter[4 - i];
		points[i]      = (struct point) {x2 - xr + q.x, y1 + yr - q.y};
		points[5 + i]  = (struct point) {x2 - xr + reverse.x, y2 - yr + reverse.y};
		points[10 + i] = (struct point) {x1 + xr - q.x, y2 - yr + q.y};
		points[15 + i] = (struct point) {x1 + xr - reverse.x, y1 + yr - reverse.y};
	}
	points[20] = points[0];
}

static int
draw_box(struct raster *raster, const void *context)
{
	const struct corners *box    = context;
	int                   status = draw_rectangle(raster, box);
	if (status != 0 || !raster->igs->attributes.fill_perimeter)
		return status;
	const struct point points[] = {
	    {box->x1, box->y1},
            {box->x2, box->y1},
            {box->x2, box->y2},
            {box->x1, box->y2}
        };
	for (unsigned i = 0; i < 4; ++i) {
		raster->last_line = i == 3;
		segment(raster, points[i], points[(i + 1) % 4], false);
	}
	return 0;
}

int
cterm_igs_box(struct cterm_igs *igs, int x1, int y1, int x2, int y2, bool rounded)
{
	if (x1 > x2) {
		int swap = x1;
		x1       = x2;
		x2       = swap;
	}
	if (y1 > y2) {
		int swap = y1;
		y1       = y2;
		y2       = swap;
	}
	if (rounded) {
		struct point points[21];
		rounded_points(igs, x1, y1, x2, y2, points);
		return patterned_polygon(igs, points, 21);
	}
	const struct corners box = {x1, y1, x2, y2};
	return draw_on_screen(igs, igs->attributes.fill_pen, draw_box, &box);
}

static unsigned
circle_table(int width, int xsize, int ysize, int circle[40])
{
	int x = 0, y = (width + 1) / 2, decision = 3 - 2 * y;
	while (x < y) {
		circle[y] = x;
		circle[x] = y;
		if (decision < 0)
			decision += 4 * x + 6;
		else {
			decision += 4 * (x - y) + 10;
			--y;
		}
		++x;
	}
	if (x == y)
		circle[x] = x;
	unsigned rows = (unsigned)((width * xsize / ysize) / 2 + 1);
	x             = 0;
	for (unsigned i = 0; i < rows; ++i) {
		y       = ((2 * (int)i + 1) * ysize / xsize) / 2;
		int sum = 0;
		for (int j = x; j <= y; ++j)
			sum += circle[j];
		circle[i] = sum / (y - x + 1);
		x         = y + 1;
	}
	return rows;
}

static struct point
perpendicular(struct point vector, const int circle[40], unsigned rows)
{
	int     x = abs(vector.x), y = abs(vector.y);
	int     u = circle[0], v = 0, best_u = u, best_v = 0;
	int64_t minimum = INT64_MAX;
	for (;;) {
		int64_t magnitude = (int64_t)u * y - (int64_t)v * x;
		if (magnitude < 0)
			magnitude = -magnitude;
		if (magnitude < minimum || (magnitude == minimum && abs(u - v) < abs(best_u - best_v))) {
			minimum = magnitude;
			best_u  = u;
			best_v  = v;
		}
		else
			break;
		if (v == (int)rows - 1) {
			if (u == 1)
				break;
			--u;
		}
		else if (circle[v + 1] >= u - 1) {
			++v;
			u = circle[v];
		}
		else
			--u;
	}
	return (struct point) {vector.x < 0 ? -best_u : best_u, vector.y < 0 ? -best_v : best_v};
}

static void
disc(struct raster *raster, struct point centre, const int circle[40], unsigned rows)
{
	for (unsigned i = 0; i < rows; ++i) {
		segment(raster, (struct point) {centre.x - circle[i], centre.y - (int)i},
		    (struct point) {centre.x + circle[i], centre.y - (int)i}, true);
		if (i != 0)
			segment(raster, (struct point) {centre.x - circle[i], centre.y + (int)i},
			    (struct point) {centre.x + circle[i], centre.y + (int)i}, true);
	}
}

static int
vector_length(int x, int y)
{
	uint64_t value = (uint64_t)((int64_t)x * x + (int64_t)y * y), root = 0;
	uint64_t bit = UINT64_C(1) << 62;
	while (bit > value)
		bit >>= 2;
	while (bit != 0) {
		if (value >= root + bit) {
			value -= root + bit;
			root = (root >> 1) + bit;
		}
		else
			root >>= 1;
		bit >>= 2;
	}
	return (int)root;
}

static void
arrow(struct raster *raster, struct point *points, size_t count, bool begin, int width, int xs, int ys)
{
	size_t       tip = begin ? 0 : count - 1, candidate = tip;
	struct point end    = points[tip];
	int          length = width == 1 ? 8 : 3 * width - 1, half = length / 2;
	int          dx = 0, dy = 0, distance = 0;
	/* Find the first vertex beyond the head, skipping short/repeated pairs.
	 * Only the private point copy is shortened, including skipped vertices. */
	for (size_t i = 1; i < count; ++i) {
		candidate = begin ? i : count - 1 - i;
		dx        = end.x - points[candidate].x;
		dy        = clip_ratio(end.y - points[candidate].y, ys, xs);
		distance  = vector_length(dx, dy);
		if (distance >= length)
			break;
	}
	if (distance < length)
		return;
	/* Keep both rounds of the native rotation; combining the fractions
	 * changes small heads and aspect-corrected diagonals. */
	int hx                        = clip_ratio(length, clip_ratio(dx, 1000, distance), 1000);
	int hy                        = clip_ratio(length, clip_ratio(dy, 1000, distance), 1000);
	int bx                        = clip_ratio(half, clip_ratio(dy, -1000, distance), 1000);
	int by                        = clip_ratio(half, clip_ratio(dx, 1000, distance), 1000);
	hy                            = clip_ratio(hy, xs, ys);
	by                            = clip_ratio(by, xs, ys);
	const struct point triangle[] = {
	    {end.x + bx - hx, end.y + by - hy},
            {end.x - bx - hx, end.y - by - hy},
            end
        };
	polygon(raster, triangle, 3);
	points[tip] = (struct point) {end.x - hx, end.y - hy};
	if (begin) {
		for (size_t i = 1; i < candidate; ++i)
			points[i] = points[tip];
	}
	else {
		for (size_t i = count - 2; i > candidate; --i)
			points[i] = points[tip];
	}
}

static void
arrows(struct raster *raster, struct point *points, size_t count, int width, int begin, int end, int xs, int ys)
{
	raster->mask          = 0xffff;
	struct point original = points[0];
	if (begin & 1)
		arrow(raster, points, count, true, width, xs, ys);
	struct point shortened = points[0];
	if (end & 1) {
		points[0] = original;
		arrow(raster, points, count, false, width, xs, ys);
		points[0] = shortened;
	}
}

struct polyline {
	const int *coordinates;
	size_t     count;
	bool       caps;
};

static int
draw_polyline(struct raster *raster, const void *context)
{
	const struct polyline *path        = context;
	const int             *coordinates = path->coordinates;
	size_t                 count       = path->count;
	struct cterm_igs      *igs         = raster->igs;
	struct point           points[CURVE_STEPS_MAX + 1];
	for (size_t i = 0; i < count; ++i)
		points[i] = (struct point) {coordinates[2 * i], coordinates[2 * i + 1]};
	static const uint16_t styles[] = {0xffff, 0xfff0, 0xc0c0, 0xff18, 0xff00, 0xf191};
	int                   type = igs->attributes.line_type, width = igs->attributes.line_width;
	if (type < 1 || type > 7 || width < 1 || width > 39 || (width & 1) == 0)
		return IO_ERROR_INVALID_ARGUMENT;
	raster->mask = type == 7 ? igs->attributes.user_line : styles[type - 1];
	int xs       = igs->resolution == 0 ? 338 : igs->resolution == 1 ? 169 : 372;
	int ys = 372, begin = path->caps ? igs->attributes.line_begin : 0,
	    end = path->caps ? igs->attributes.line_end : 0;
	if (width == 1) {
		for (size_t i = 1; i < count; ++i) {
			raster->last_line = i + 1 == count;
			segment(raster, points[i - 1], points[i], false);
		}
		if ((begin | end) & 1)
			arrows(raster, points, count, width, begin, end, xs, ys);
	}
	else {
		int      circle[40] = {0};
		unsigned rows       = circle_table(width, xs, ys, circle);
		if ((begin | end) & 1)
			arrows(raster, points, count, width, begin, end, xs, ys);
		raster->mask = 0xffff;
		if (begin != 0)
			disc(raster, points[0], circle, rows);
		struct point first = points[0];
		for (size_t i = 1; i < count; ++i) {
			struct point last = points[i];
			int          dx = last.x - first.x, dy = last.y - first.y;
			if (dx == 0 && dy == 0)
				continue;
			struct point offset;
			if (dx == 0)
				offset = (struct point) {circle[0], 0};
			else if (dy == 0)
				offset = (struct point) {0, (int)rows - 1};
			else
				offset =
				    perpendicular((struct point) {clip_ratio(-dy, ys, xs), clip_ratio(dx, xs, ys)},
					circle, rows);
			const struct point box[] = {
			    {first.x + offset.x, first.y + offset.y},
                            {first.x - offset.x, first.y - offset.y},
			    {last.x - offset.x,  last.y - offset.y },
                            {last.x + offset.x,  last.y + offset.y }
                        };
			polygon(raster, box, 4);
			if (i + 1 < count || end != 0)
				disc(raster, last, circle, rows);
			first = last;
		}
	}
	return 0;
}

static int
render_polyline(struct cterm_igs *igs, const int *coordinates, size_t count, bool caps)
{
	if (coordinates == NULL || count < 2 || count > CURVE_STEPS_MAX + 1)
		return IO_ERROR_INVALID_ARGUMENT;
	const struct polyline path = {coordinates, count, caps};
	return draw_on_screen(igs, igs->attributes.line_pen, draw_polyline, &path);
}

int
cterm_igs_polyline(struct cterm_igs *igs, const int *coordinates, size_t count)
{
	if (count > CTERM_IGS_MAX_POINTS)
		return IO_ERROR_INVALID_ARGUMENT;
	return render_polyline(igs, coordinates, count, true);
}

static int
outline_curve(struct cterm_igs *igs, int x, int y, int radius, int yr, int begin_degrees, int end_degrees)
{
	if (curve_rejected(igs, x, y, radius, yr))
		return 0;
	/* Use wide degree-to-tenths arithmetic and retain the native single
	 * negative-delta adjustment. Trig alone reduces periodic arguments. */
	int begin = begin_degrees * 10, end = end_degrees * 10, delta = end - begin;
	if (delta < 0)
		delta += 3600;
	struct point points[CURVE_STEPS_MAX + 1];
	unsigned     count = curve_points(points, x, y, radius, yr, begin, end, delta);
	int          coordinates[2 * (CURVE_STEPS_MAX + 1)];
	for (unsigned i = 0; i < count; ++i) {
		coordinates[2 * i]     = points[i].x;
		coordinates[2 * i + 1] = points[i].y;
	}
	return render_polyline(igs, coordinates, count, true);
}

int
cterm_igs_arc(struct cterm_igs *igs, int x, int y, int radius, int begin_degrees, int end_degrees)
{
	int xs = igs->resolution == 0 ? 338 : igs->resolution == 1 ? 169 : 372;
	return outline_curve(igs, x, y, radius, clip_ratio(radius, xs, 372), begin_degrees, end_degrees);
}

int
cterm_igs_ellarc(struct cterm_igs *igs, int x, int y, int x_radius, int y_radius, int begin_degrees,
    int end_degrees)
{
	/* IGS's raster-coordinate workstation preserves both supplied radii. */
	return outline_curve(igs, x, y, x_radius, y_radius, begin_degrees, end_degrees);
}

int
cterm_igs_rounded_outline(struct cterm_igs *igs, int x1, int y1, int x2, int y2)
{
	if (x1 > x2) {
		int swap = x1;
		x1       = x2;
		x2       = swap;
	}
	if (y1 > y2) {
		int swap = y1;
		y1       = y2;
		y2       = swap;
	}
	struct point points[21];
	int          coordinates[42];
	rounded_points(igs, x1, y1, x2, y2, points);
	for (unsigned i = 0; i < 21; ++i) {
		coordinates[2 * i]     = points[i].x;
		coordinates[2 * i + 1] = points[i].y;
	}
	/* GDP8 disables endpoint caps for both thin and wide traversal, then
	 * restores the caller's settings. Keep those settings untouched here. */
	return render_polyline(igs, coordinates, 21, false);
}

int
cterm_igs_line(struct cterm_igs *igs, int x1, int y1, int x2, int y2)
{
	const int coordinates[] = {x1, y1, x2, y2};
	int       status        = cterm_igs_polyline(igs, coordinates, 2);
	if (status == 0) {
		igs->draw_start_x = x1;
		igs->draw_start_y = y1;
		igs->draw_x       = x2;
		igs->draw_y       = y2;
	}
	return status;
}
