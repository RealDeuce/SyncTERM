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
extern const struct lod_resource lod_FONT8X12_FNT, lod_FONT8X14_FNT;
extern const struct lod_resource lod_ACCURSED_GDM, lod_COLDWIND_GDM, lod_CPU_GDM, lod_DEATH_GDM;
extern const struct lod_resource lod_EEEE_GDM, lod_ETERNAL_GDM, lod_FATE_GDM, lod_FIRE_GDM;
extern const struct lod_resource lod_KILL_INC_GDM, lod_MYSTERY2_GDM, lod_TALAMASC_GDM, lod_WITCHING_GDM;
#endif
