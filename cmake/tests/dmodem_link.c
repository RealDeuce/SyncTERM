/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdlib.h>

#include <dmodem_embed.h>

/* Exercise the complete static link from C without opening a SIP account. */
int
main(void)
{
	dmodem_embed_config cfg;
	dmodem_embed       *modem;

	dmodem_embed_config_init(&cfg);
	if (cfg.line != DMODEM_EMBED_SIP || !(dmodem_embed_lines() & (1 << DMODEM_EMBED_SIP)))
		return EXIT_FAILURE;
	modem = dmodem_embed_new();
	if (modem == NULL)
		return EXIT_FAILURE;
	dmodem_embed_on_audio(modem, NULL, NULL);
	dmodem_embed_free(modem);
	return EXIT_SUCCESS;
}
