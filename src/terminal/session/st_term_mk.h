// SPDX-License-Identifier: BSD-2-Clause
#ifndef ST_TERM_MK_H
#define ST_TERM_MK_H
#include "st_term.h"
bool st_term_mk_invitation(unsigned *matched, uint8_t byte);
int  st_term_mk_run(st_term_session_t *, const struct st_term_config *);
#endif
