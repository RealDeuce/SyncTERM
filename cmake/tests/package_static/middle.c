/* SPDX-License-Identifier: BSD-2-Clause */
int leaf(void);

int
middle(void)
{
	return leaf() + 1;
}
