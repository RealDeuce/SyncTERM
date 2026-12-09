/* Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#ifndef ST_CONSOLE_SDL_DRIVER_H_
#define ST_CONSOLE_SDL_DRIVER_H_

#include <stdbool.h>
#include <string.h>

static inline bool
st_console_sdl_driver_allowed(const char *driver, bool explicit_driver)
{
	/* SDL can successfully initialize an invisible window or a text renderer. */
	return driver != NULL && (explicit_driver
	    || (strcmp(driver, "offscreen") != 0 && strcmp(driver, "dummy") != 0
	        && strcmp(driver, "caca") != 0 && strcmp(driver, "aalib") != 0));
}

#endif
