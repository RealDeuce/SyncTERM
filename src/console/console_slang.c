/* RetroArch Slang preset execution via librashader's versioned C API. */
/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>

#include "console_config.h"
#include "console_slang.h"
#include "io_error.h"
#include "st_console.h"
#if ST_CONSOLE_HAVE_SLANG
 #define LIBRA_RUNTIME_OPENGL
 #include <float.h>
 #include <math.h>
 #include <stdlib.h>
 #include <string.h>

 #include <librashader.h>

 #include "decimal_double.h"
 #include "dynamic_library.h"
 #include "st_threads.h"

struct st_slang {
	libra_gl_filter_chain_t   handle;
	libra_preset_param_list_t params;
	bool                      have_params;
	float                     warp_x, warp_y;
};

 #define SLANG_API(X)                                                                                   \
	 X(instance_abi_version)                                                                        \
	 X(instance_api_version)                                                                        \
	 X(error_write) X(error_free) X(error_free_string) X(preset_create_with_options) X(preset_free) \
	     X(preset_get_runtime_params) X(preset_free_runtime_params) X(gl_filter_chain_create)       \
		 X(gl_filter_chain_set_param) X(gl_filter_chain_frame) X(gl_filter_chain_free)

 #define DECLARE(name) PFN_libra_##name name;

static struct {
	SLANG_API(DECLARE)
	bool ready;
} api;

 #undef DECLARE
static st_once_flag_t once = ST_ONCE_FLAG_INIT;

static void
load_runtime(void)
{
 #if ST_DEP_LIBRASHADER_LINKED
  #define LOAD(name) api.name = libra_##name;
 #else
	dynamic_library_t *library;
	const char        *names[] = {"rashader", "librashader"};
	if (dynamic_library_open(&library, names, 2, 2, DYNAMIC_LIBRARY_LOCAL) != 0)
		return;
  #define LOAD(name)                                                                           \
	  do {                                                                                 \
		  void *symbol = dynamic_library_symbol(library, "libra_" #name);              \
		  if (!symbol) {                                                               \
			  (void)dynamic_library_close(library);                                \
			  return;                                                              \
		  }                                                                            \
		  _Static_assert(sizeof(symbol) == sizeof(api.name), "function pointer size"); \
		  memcpy(&api.name, &symbol, sizeof(symbol));                                  \
	  } while (0);
 #endif
	SLANG_API(LOAD)
 #undef LOAD
	api.ready = api.instance_abi_version() == LIBRASHADER_CURRENT_ABI && api.instance_api_version() >= 2;
}

static int
check(libra_error_t error)
{
	if (!error)
		return 0;
	char *message = NULL;
	api.error_write(error, &message);
	fprintf(stderr, "Slang scaler: %s\n", message ? message : "unknown error");
	if (message)
		api.error_free_string(&message);
	api.error_free(&error);
	return IO_ERROR_IO;
}

static int
open_preset(const char *path, libra_shader_preset_t *preset)
{
	st_call_once(&once, load_runtime);
	if (!api.ready) {
		fprintf(stderr, "Slang presets require a compatible librashader OpenGL runtime (ABI %u).\n",
		    (unsigned)LIBRASHADER_CURRENT_ABI);
		return IO_ERROR_NOT_SUPPORTED;
	}
	libra_preset_opt_t options = {.version = 2, .original_aspect_uniforms = true, .frametime_uniforms = true};
	return check(api.preset_create_with_options(path, NULL, &options, preset));
}

static bool
adjustable(const libra_preset_param_t *p)
{
	return p->name && *p->name && !strpbrk(p->name, " =\t\r\n") && isfinite(p->initial) && isfinite(p->minimum)
	       && isfinite(p->maximum) && p->minimum < p->maximum;
}

/* Match only parameters still present in the preset. A replacement pack may
 * have changed a range or dropped a control since these overrides were saved. */
static float
parameter_value(const libra_preset_param_t *p, const char *values)
{
	size_t length = strlen(p->name);
	for (const char *item = values; item && *item;) {
		const char *end = item + strcspn(item, " ");
		if ((size_t)(end - item) > length && item[length] == '=' && !memcmp(item, p->name, length)) {
			double value;
			if (decimal_parse_double(item + length + 1, end, &value) && value >= -FLT_MAX
			    && value <= FLT_MAX && (float)value >= p->minimum && (float)value <= p->maximum)
				return (float)value;
		}
		item = *end ? end + 1 : end;
	}
	return p->initial;
}

int
st_console_gl_parameters(const char *path, const char *parameters, st_console_gl_parameter_fn visit, void *context)
{
	if (!path || !visit)
		return IO_ERROR_INVALID_ARGUMENT;
	libra_shader_preset_t preset = NULL;
	int                   status = open_preset(path, &preset);
	if (status)
		return status;
	libra_preset_param_list_t params;
	status = check(api.preset_get_runtime_params(&preset, &params));
	if (!status) {
		for (uint64_t i = 0; i < params.length; ++i) {
			const libra_preset_param_t *p = &params.parameters[i];
			if (adjustable(p)) {
				struct st_console_gl_parameter param = {
				    .name        = p->name,
				    .description = p->description ? p->description : "",
				    .initial     = p->initial,
				    .minimum     = p->minimum,
				    .maximum     = p->maximum,
				    .step        = isfinite(p->step) && p->step > 0 ? p->step : 0,
				    .value       = parameter_value(p, parameters),
				};
				visit(context, &param);
			}
		}
		check(api.preset_free_runtime_params(params));
	}
	check(api.preset_free(&preset));
	return status;
}

static int
apply_parameters(struct st_slang *chain, const char *parameters, bool initial)
{
	if (!chain->have_params)
		return parameters && *parameters ? IO_ERROR_NOT_SUPPORTED : 0;
	for (uint64_t i = 0; i < chain->params.length; ++i) {
		const libra_preset_param_t *p = &chain->params.parameters[i];
		if (adjustable(p)) {
			float value = parameter_value(p, parameters);
			/* Only presets opting into the Lottes coordinate transform
			 * use these names. Other shaders own their geometry. */
			if (!strcmp(p->name, "ST_WARP_X"))
				chain->warp_x = fminf(0.125f, fmaxf(0, value));
			if (!strcmp(p->name, "ST_WARP_Y"))
				chain->warp_y = fminf(0.125f, fmaxf(0, value));
			/* A new chain already has its preset values. */
			if (initial && (!parameters || !*parameters))
				continue;
			int status = check(api.gl_filter_chain_set_param(&chain->handle, p->name, value));
			if (status)
				return status;
		}
	}
	return 0;
}

int
st_slang_set_parameters(struct st_slang *chain, const char *parameters)
{
	return apply_parameters(chain, parameters, false);
}

int
st_slang_create(struct st_slang **result, const char *path, const void *(*symbol)(const char *),
    const char *parameters)
{
	libra_shader_preset_t preset = NULL;
	int                   status = open_preset(path, &preset);
	if (status)
		return status;
	struct st_slang *chain = calloc(1, sizeof(*chain));
	if (!chain) {
		check(api.preset_free(&preset));
		return IO_ERROR_OUT_OF_MEMORY;
	}
	/* Creating the filter chain consumes the preset. Keep the independently
	 * owned parameter list for in-place changes and restoring defaults. */
	chain->have_params       = check(api.preset_get_runtime_params(&preset, &chain->params)) == 0;
	filter_chain_gl_opt_t gl = {.version = 2};
	status                   = check(api.gl_filter_chain_create(&preset, symbol, &gl, &chain->handle));
	if (preset)
		check(api.preset_free(&preset));
	if (!status)
		status = apply_parameters(chain, parameters, true);
	if (status)
		st_slang_free(chain);
	else
		*result = chain;
	return status;
}

void
st_slang_free(struct st_slang *chain)
{
	if (chain) {
		if (chain->have_params)
			check(api.preset_free_runtime_params(chain->params));
		if (chain->handle)
			check(api.gl_filter_chain_free(&chain->handle));
		free(chain);
	}
}

int
st_slang_frame(struct st_slang *chain, size_t count, uint32_t source, uint32_t width, uint32_t height,
    uint32_t target, uint32_t output_width, uint32_t output_height, uint32_t elapsed)
{
	const uint32_t   rgba8   = 0x8058;
	libra_image_gl_t input   = {source, rgba8, width, height};
	libra_image_gl_t output  = {target, rgba8, output_width, output_height};
	/* History resets create a fresh chain. On its first frame librashader
	 * 0.12.1 would clear framebuffers before attaching their textures. */
	frame_gl_opt_t   options = {.version = 2,
	    .clear_history                   = false,
	    .frame_direction                 = 1,
	    .total_subframes                 = 1,
	    .current_subframe                = 1,
	    .aspect_ratio                    = (float)output_width / output_height,
	    .frames_per_second               = 60,
	    .frametime_delta                 = elapsed};
	return check(api.gl_filter_chain_frame(&chain->handle, count, input, output, NULL, NULL, &options));
}
#else
int
st_console_gl_parameters(const char *path, const char *parameters, st_console_gl_parameter_fn visit, void *context)
{
	(void)path;
	(void)parameters;
	(void)visit;
	(void)context;
	return IO_ERROR_NOT_SUPPORTED;
}

int
st_slang_set_parameters(struct st_slang *chain, const char *parameters)
{
	(void)chain;
	(void)parameters;
	return IO_ERROR_NOT_SUPPORTED;
}

int
st_slang_create(struct st_slang **result, const char *path, const void *(*symbol)(const char *),
    const char *parameters)
{
	(void)result;
	(void)path;
	(void)symbol;
	(void)parameters;
	fprintf(stderr, "Slang presets require a build with librashader support (ST_CONSOLE_SLANG).\n");
	return IO_ERROR_NOT_SUPPORTED;
}

void
st_slang_free(struct st_slang *chain)
{
	(void)chain;
}

int
st_slang_frame(struct st_slang *chain, size_t count, uint32_t source, uint32_t width, uint32_t height,
    uint32_t target, uint32_t output_width, uint32_t output_height, uint32_t elapsed)
{
	(void)chain;
	(void)count;
	(void)source;
	(void)width;
	(void)height;
	(void)target;
	(void)output_width;
	(void)output_height;
	(void)elapsed;
	return IO_ERROR_NOT_SUPPORTED;
}
#endif

void
st_slang_warp(const struct st_slang *chain, float *x, float *y)
{
#if ST_CONSOLE_HAVE_SLANG
	*x = chain ? chain->warp_x : 0;
	*y = chain ? chain->warp_y : 0;
#else
	(void)chain;
	*x = *y = 0;
#endif
}
