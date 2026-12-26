/* Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "wren.h"

static bool duplicate_method, large_number;

static void
report_error(WrenVM *vm, WrenErrorType type, const char *module, int line, const char *message)
{
	(void)vm;
	(void)module;
	(void)line;
	if (type == WREN_ERROR_COMPILE) {
		if (strstr(message, "Class Sample already defines a method 'f'."))
			duplicate_method = true;
		if (strstr(message, "Number literal was too large"))
			large_number = true;
	}
}

/* A consumer of just the VM, without unrelated libraries supplying libm. */
int
main(void)
{
	WrenConfiguration   configuration;
	WrenVM             *vm;
	WrenInterpretResult result;

	wrenInitConfiguration(&configuration);
	configuration.errorFn = report_error;
	vm = wrenNewVM(&configuration);
	if (vm == NULL)
		return EXIT_FAILURE;
	result = wrenInterpret(vm, "link_test", "if (9.sqrt != 3) Fiber.abort(\"sqrt failed\")\n");
	wrenInterpret(vm, "duplicate", "class Sample {\n f { 1 }\n f { 2 }\n}\n");
	wrenInterpret(vm, "range", "var tooLarge = 1e9999\n");
	wrenFreeVM(vm);
	return result == WREN_RESULT_SUCCESS && duplicate_method && large_number ? EXIT_SUCCESS : EXIT_FAILURE;
}
