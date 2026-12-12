/* VIC-II bitmap pixels in eight-byte cells with shared colour attributes. */
/* SPDX-License-Identifier: BSD-2-Clause */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "io_error.h"
#include "turbo_internal.h"

static int
word(const uint8_t *bytes)
{
	return bytes[0] + bytes[1] * 256;
}

static int
width(const struct turbo_video *v)
{
	return v->mode == 2 ? 160 : 320;
}

static unsigned
cell_at(const struct turbo_video *v, int x, int y)
{
	return (y / 8) * 40 + x / (v->mode == 2 ? 4 : 8);
}

static unsigned
shift_at(const struct turbo_video *v, int x)
{
	return v->mode == 2 ? 6 - 2 * (x & 3) : 7 - (x & 7);
}

static void
plot(struct turbo_video *v, int x, int y, unsigned pen)
{
	if (x < 0 || x >= width(v) || y < 0 || y >= 200)
		return;
	unsigned cell   = cell_at(v, x, y);
	uint8_t *screen = &v->ram[0x400 + cell];
	uint8_t *bits   = &v->ram[0x2000 + cell * 8 + (y & 7)];
	unsigned shift  = shift_at(v, x);
	unsigned mask   = v->mode == 2 ? 3 : 1;
	if (pen == 1)
		*screen = (*screen & 15) | (v->pens[1] << 4);
	else if (pen == 2 || (pen == 0 && v->mode == 1))
		*screen = (*screen & 0xf0) | (pen == 2 ? v->pens[2] : 0);
	else if (pen == 3)
		v->ram[0xd800 + cell] = v->pens[3];
	if (v->mode == 1)
		pen = pen != 0;
	*bits = (*bits & ~(mask << shift)) | (pen << shift);
}

static void
line(struct turbo_video *v, int x, int y, int end_x, int end_y, unsigned pen)
{
	int dx = abs(end_x - x), dy = -abs(end_y - y);
	int step_x = x < end_x ? 1 : -1, step_y = y < end_y ? 1 : -1;
	int error = dx + dy;
	for (;;) {
		plot(v, x, y, pen);
		if (x == end_x && y == end_y)
			break;
		int twice = error * 2;
		if (twice >= dy) {
			error += dy;
			x += step_x;
		}
		if (twice <= dx) {
			error += dx;
			y += step_y;
		}
	}
}

static void
ellipse(struct turbo_video *v, int x, int y, int rx, int ry, unsigned pen)
{
	if (!rx || !ry) {
		line(v, x - rx, y - ry, x + rx, y + ry, pen);
		return;
	}
	/* Sample both axes so steep and shallow portions remain connected.
	 * Limit traversal to the visible axes even for a large offscreen oval. */
	for (int px = 0; px < width(v); ++px) {
		double f = (double)(px - x) / rx;
		if (fabs(f) <= 1) {
			int h = (int)lround(ry * sqrt(1 - f * f));
			plot(v, px, y - h, pen);
			plot(v, px, y + h, pen);
		}
	}
	for (int py = 0; py < 200; ++py) {
		double f = (double)(py - y) / ry;
		if (fabs(f) <= 1) {
			int w = (int)lround(rx * sqrt(1 - f * f));
			plot(v, x - w, py, pen);
			plot(v, x + w, py, pen);
		}
	}
}

static bool
fill_point(struct turbo_video *v, int x, int y, unsigned pen)
{
	if (x < 0 || x >= width(v) || y < 0 || y >= 200)
		return false;
	unsigned mask = v->mode == 2 ? 3 : 1;
	unsigned bits = v->ram[0x2000 + cell_at(v, x, y) * 8 + (y & 7)];
	if (((bits >> shift_at(v, x)) & mask) == pen)
		return false;
	plot(v, x, y, pen);
	return true;
}

static int
fill(struct turbo_video *v, int x, int y, unsigned pen)
{
	int       w     = width(v);
	uint16_t *queue = malloc((size_t)w * 200 * sizeof(*queue));
	if (!queue)
		return IO_ERROR_OUT_OF_MEMORY;
	size_t used = 0;
	if (fill_point(v, x, y, pen))
		queue[used++] = y * w + x;
	for (size_t i = 0; i < used; ++i) {
		int              px = queue[i] % w, py = queue[i] / w;
		static const int offsets[][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
		for (unsigned d = 0; d < 4; ++d) {
			int nx = px + offsets[d][0], ny = py + offsets[d][1];
			if (fill_point(v, nx, ny, pen))
				queue[used++] = ny * w + nx;
		}
	}
	free(queue);
	return 0;
}

int
turbo_draw(struct st_turbo56k *t)
{
	struct turbo_video *v = &t->video;
	uint8_t            *a = t->args;
	if (t->cmd == 0x98) {
		unsigned cells = v->split ? v->split * 40 : 1000;
		memset(v->ram + 0x2000, 0, 8192);
		memset(v->ram + 0x400, v->pens[1] * 16 + (v->mode == 2 ? v->pens[2] : 0), cells);
		memset(v->ram + 0xd800, v->pens[3], cells);
		return 0;
	}
	unsigned pen = a[0];
	if (pen > 3)
		return 0;
	if (t->cmd == 0x99) {
		v->pens[pen] = a[1] & 15;
		if (!pen)
			v->background = v->pens[0];
		return 0;
	}
	if (!v->mode)
		return 0;
	int x = word(a + 1), y = word(a + 3), x2 = word(a + 5), y2 = word(a + 7);
	switch (t->cmd) {
		case 0x9a:
			plot(v, x, y, pen);
			break;
		case 0x9b:
			line(v, x, y, x2, y2, pen);
			break;
		case 0x9c:
			if (a[9]) {
				int left = x < x2 ? x : x2, right = x < x2 ? x2 : x;
				int top = y < y2 ? y : y2, bottom = y < y2 ? y2 : y;
				for (int row = top; row <= bottom && row < 200; ++row)
					for (int col = left; col <= right && col < width(v); ++col)
						plot(v, col, row, pen);
			}
			else {
				line(v, x, y, x2, y, pen);
				line(v, x2, y, x2, y2, pen);
				line(v, x2, y2, x, y2, pen);
				line(v, x, y2, x, y, pen);
			}
			break;
		case 0x9d:
			ellipse(v, x, y, x2, y2, pen);
			break;
		case 0x9e:
			return fill(v, x, y, v->mode == 1 ? pen != 0 : pen);
	}
	return 0;
}
