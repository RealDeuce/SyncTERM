#ifndef ST_DOSBOX_H_
#define ST_DOSBOX_H_

#include <stdbool.h>

#include "st_app_paths.h"
#include "st_term.h"

struct st_dosbox_host {
	st_console_display_t      *display;
	st_console_t              *console;
	const struct st_app_paths *paths;
	const struct st_profile   *profile;
	const char                *cache;
	st_connection_t           *connection;
	struct st_audio_runtime   *audio;
};

/* A NULL program opens the local command prompt. */
int st_dosbox_run(const struct st_dosbox_host *, st_term_session_t *, const char *program, const char *arguments,
    unsigned baud);

#endif
