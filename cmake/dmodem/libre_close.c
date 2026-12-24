/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <re.h>

/* D-Modem sees this name in place of libre_close in re_main.h. */
void st_dmodem_libre_close(void);

void
st_dmodem_libre_close(void)
{
	re_thread_async_close();
	libre_close();
}
