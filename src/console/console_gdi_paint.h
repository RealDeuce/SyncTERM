/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_CONSOLE_GDI_PAINT_H
#define ST_CONSOLE_GDI_PAINT_H

#include <windows.h>

void st_console_gdi_paint_background(HDC device, const RECT *damage, const RECT *destination);

#endif
