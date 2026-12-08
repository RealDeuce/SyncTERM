/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#ifndef CTERM_PROTERM_H
#define CTERM_PROTERM_H

#include <stddef.h>
#include <stdint.h>

struct cterminal;
size_t       cterm_proterm_receive_span(const struct cterminal *, const uint8_t *, size_t);
uint32_t     cterm_proterm_wait_ms(struct cterminal *);
void         cterm_dispatch_proterm(struct cterminal *, unsigned char, int *);
typedef void (*cterm_proterm_edge_fn)(void *, unsigned);
unsigned     cterm_proterm_tone(unsigned pitch, unsigned second, unsigned duration, unsigned index,
	cterm_proterm_edge_fn edge, void *context);

#endif
