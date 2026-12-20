/* Native entry point; the console main-thread dispatcher may wrap main. */
/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include "st_application.h"

/* Audio libraries can write directly to descriptor 2 from worker threads.
 * Keep the redirection in the native launcher for the whole interactive
 * session, including audio shutdown. Respect separate diagnostic streams. */
static void
protect_terminal(void *context, st_console_display_t *display, st_audio_runtime_t *audio)
{
	enum st_console_backend backend;
	struct stat             output, errors;
	int                    *saved = context;

	(void)audio;
	if (st_console_display_get_backend(display, &backend) != 0
	    || (backend != ST_CONSOLE_BACKEND_NCURSES && backend != ST_CONSOLE_BACKEND_ANSI)
	    || !isatty(STDOUT_FILENO) || !isatty(STDERR_FILENO)
	    || fstat(STDOUT_FILENO, &output) != 0 || fstat(STDERR_FILENO, &errors) != 0
	    || output.st_rdev != errors.st_rdev)
		return;

	int sink = open("/dev/null", O_WRONLY);
	if (sink < 0)
		return;
	int original = fcntl(STDERR_FILENO, F_DUPFD, 3);
	if (original >= 0) {
		(void)fflush(stderr);
		if (fcntl(original, F_SETFD, FD_CLOEXEC) == 0 && dup2(sink, STDERR_FILENO) >= 0)
			*saved = original;
		else
			(void)close(original);
	}
	(void)close(sink);
}

int
main(int argc, char **argv)
{
	/* POSIX executable policy; libretro hosts own their signal dispositions. */
	if (signal(SIGPIPE, SIG_IGN) == SIG_ERR) {
		fputs("SyncTERM: cannot ignore SIGPIPE\n", stderr);
		return EXIT_FAILURE;
	}
	int                              saved = -1;
	const struct st_application_host host  = {.ready = protect_terminal, .context = &saved};
	int                              result = st_application_run(argc, argv, &host);
	if (saved >= 0) {
		(void)fflush(stderr);
		(void)dup2(saved, STDERR_FILENO);
		(void)close(saved);
	}
	return result;
}
