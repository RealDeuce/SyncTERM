/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_PIT_RESOURCES_H
#define ST_PIT_RESOURCES_H
#include <stddef.h>
#include <stdint.h>

struct pit_data {
	const uint8_t *data;
	size_t         size;
};
extern const struct pit_data pit_PIT_GLF, pit_INSTRUCT_GLF, pit_PIT_MNU, pit_PITFNT_NDF, pit_PITPCX_NDF,
    pit_PITFAC_NDF, pit_PITICN_NDF, pit_PITMSL_NDF, pit_PITCRD_NDF, pit_PITBAR_NDF, pit_PITVOC_NDF,
    pit_ROULETTE_NDF;
extern const struct pit_data pit_01_ans;

static inline unsigned
pit_word(const uint8_t *data)
{
	return data[0] | ((unsigned)data[1] << 8);
}

static inline void
pit_set_word(uint8_t *out, unsigned value)
{
	out[0] = (uint8_t)value;
	out[1] = (uint8_t)(value >> 8);
}

static inline uint32_t
pit_dword(const uint8_t *data)
{
	return pit_word(data) | ((uint32_t)pit_word(data + 2) << 16);
}

static inline void
pit_set_dword(uint8_t *out, uint32_t value)
{
	pit_set_word(out, value);
	pit_set_word(out + 2, value >> 16);
}
#endif
