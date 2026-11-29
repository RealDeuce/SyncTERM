/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_LOD_STOCK_H
#define ST_LOD_STOCK_H
#include <stddef.h>
#include <stdint.h>

struct lod_resource {
	const uint8_t *bytes;
	size_t         size;
};

extern const struct lod_resource lod_BMPSTD_RES, lod_BMPBIG_RES, lod_BMPBIG1_RES, lod_BMPBIG2_RES;
extern const struct lod_resource lod_ANSI_DEF, lod_LODVGA_PAL, lod_FONT8X8_FNT;
#endif
