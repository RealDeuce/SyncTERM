/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_SID_H
#define ST_SID_H

#include <stddef.h>
#include <stdint.h>

struct st_sid;

struct st_sid_write {
	uint8_t reg;
	uint8_t value;
};
struct st_sid *st_sid_create(void);
void           st_sid_destroy(struct st_sid *);
void st_sid_render(struct st_sid *, const struct st_sid_write *, size_t count, int16_t *stereo, size_t frames);

#endif
