/* SPDX-License-Identifier: BSD-2-Clause */
#include "entry.h"

int middle(void);

int
entry(void)
{
	return middle() + 1;
}
