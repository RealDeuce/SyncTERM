// SPDX-License-Identifier: BSD-2-Clause
#ifndef ST_MK_STOCK_H
#define ST_MK_STOCK_H
#include <stddef.h>
#include <stdint.h>

struct mk_resource {
	const uint8_t *bytes;
	size_t         size;
};

const struct mk_resource *mk_stock_resource(const char *name);
#endif
