/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "filesystem.h"
#include "ini.h"
#include "io_error.h"
#include "st_app_paths.h"
#include "st_emoji_catalog.h"
#include "st_profile.h"
#include "st_settings.h"

#ifndef ST_SETTINGS_TEST_DIRECTORY
 #error "ST_SETTINGS_TEST_DIRECTORY is required"
#endif

#define CHECK(e)                                                                        \
	do {                                                                            \
		if (!(e)) {                                                             \
			fprintf(stderr, "failed: %s:%d: %s\n", __FILE__, __LINE__, #e); \
			return 1;                                                       \
		}                                                                       \
	} while (0)

static int
rewrite_value(const char *path, const char *key, int value)
{
	ini_document_t *document = NULL;
	ini_section_t  *section;
	FILE           *stream;
	int             status = fs_open(&stream, path, "rb");

	if (status == 0) {
		status = ini_document_read(&document, stream);
		(void)fclose(stream);
	}
	if (status == 0) {
		section = ini_document_find_section(document, "SyncTERM");
		status  = ini_section_set_int64(section, key, value, &ini_default_style);
	}
	if (status == 0)
		status = fs_open(&stream, path, "wb");
	if (status == 0) {
		status = ini_document_write(document, stream);
		if (fclose(stream) != 0 && status == 0)
			status = IO_ERROR_IO;
	}
	ini_document_free(&document);
	return status;
}

static int
write_text(const char *path, const char *text)
{
	FILE  *stream = NULL;
	size_t size   = strlen(text);
	size_t written;
	int    close_status;

	if (fs_open(&stream, path, "wb") != 0)
		return -1;
	written      = fwrite(text, 1, size, stream);
	close_status = fclose(stream);
	return written == size && close_status == 0 ? 0 : -1;
}

static int
read_document(const char *path, ini_document_t **document)
{
	FILE *stream = NULL;
	int   status = fs_open(&stream, path, "rb");

	if (status == 0) {
		status = ini_document_read(document, stream);
		if (fclose(stream) != 0 && status == 0)
			status = IO_ERROR_IO;
	}
	return status;
}

static int
test_main_ui(const char *path)
{
	const char *values[] = {"", "MainUI=Retro\n", "MainUI=Classic\n", "MainUI=unknown\n", "MainUI=2\n",
	    "MainUI=-1\n", "MainUI=18446744073709551615\n"};
	for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); ++i) {
		char text[128];
		(void)snprintf(text, sizeof(text), "[SyncTERM]\n%sUnknown=preserve\n", values[i]);
		CHECK(write_text(path, text) == 0);
		CHECK(st_settings_reload() == 0);
		CHECK(st_settings.main_ui == (i == 1 ? ST_MAIN_UI_DOS : ST_MAIN_UI_CLASSIC));
	}
	CHECK(write_text(path, "[SyncTERM]\nMainUI=dOs\nUnknown=preserve\n") == 0);
	CHECK(st_settings_reload() == 0 && st_settings.main_ui == ST_MAIN_UI_DOS);
	CHECK(write_text(path, "[SyncTERM]\nMainUI=Classic\nUnknown=preserve\n") == 0);
	CHECK(st_settings_reload() == 0);
	struct st_settings draft;
	st_settings_init(&draft);
	CHECK(st_settings_copy(&draft, &st_settings));
	CHECK(draft.sip_port == 5060 && !*draft.sip_user && !*draft.sip_domain);
	strcpy(draft.sip_domain, "sip.example:5070");
	strcpy(draft.sip_user, "test");
	strcpy(draft.sip_password_ref, "account-reference");
	CHECK(draft.dmodem_sound);
	draft.dmodem_sound = false;
	strcpy(draft.dmodem_init, "ATX3");
	CHECK(st_sip_is_voipms("voip.ms") && st_sip_is_voipms("Toronto1.VOIP.MS:5060"));
	CHECK(!st_sip_is_voipms("notvoip.ms") && !st_sip_is_voipms("voip.ms.example"));
	CHECK(!st_sip_is_voipms("voip.ms:bad") && !st_sip_is_voipms("x@host.voip.ms"));
	CHECK(!*draft.voipms_email && !*draft.voipms_password_ref && !draft.voipms_value);
	strcpy(draft.voipms_email, "test@example.org");
	strcpy(draft.voipms_password_ref, "api-reference");
	draft.voipms_value = true;
	draft.sip_port = 5100;
	draft.main_ui = ST_MAIN_UI_DOS;
	CHECK(st_settings.main_ui == ST_MAIN_UI_CLASSIC);
	CHECK(rewrite_value(path, "ScrollBackLines", 987) == 0);
	CHECK(st_settings_save_value(&draft) == 0);
	CHECK(st_settings.main_ui == ST_MAIN_UI_DOS);
	CHECK(st_settings_reload() == 0 && st_settings.main_ui == ST_MAIN_UI_DOS);
	CHECK(st_settings.scrollback_lines == 987);
	CHECK(st_settings.sip_port == 5100 && !strcmp(st_settings.sip_domain, "sip.example:5070"));
	CHECK(!st_settings.dmodem_sound);
	CHECK(!strcmp(st_settings.sip_user, "test") && !strcmp(st_settings.dmodem_init, "ATX3"));
	CHECK(!strcmp(st_settings.sip_password_ref, "account-reference"));
	CHECK(!strcmp(st_settings.voipms_email, "test@example.org") && st_settings.voipms_value);
	CHECK(!strcmp(st_settings.voipms_password_ref, "api-reference"));
	ini_document_t *document = NULL;
	CHECK(read_document(path, &document) == 0);
	ini_section_t *section = ini_document_find_section(document, "SyncTERM");
	CHECK(strcmp(ini_section_get_string(section, "MainUI", ""), "Retro") == 0);
	CHECK(strcmp(ini_section_get_string(section, "Unknown", ""), "preserve") == 0);
	ini_document_free(&document);
	st_settings_dispose(&draft);
	return 0;
}

static int
test_font_draft(const char *path)
{
	struct st_settings_font_draft first;
	struct st_settings_font_draft second;
	struct st_settings            stale;
	ini_document_t               *document = NULL;
	ini_section_t                *sync;

	CHECK(write_text(path,
		  "; preserve font save\n[SyncTERM]\nScrollBackLines=123\n"
		  "Unknown=preserve\n[Font:First]\nPath8x16=/fonts/first.f16\n"
		  "[Font:first]\nPath8x8=/fonts/duplicate.f8\n"
		  "[Font:]\nPath8x14=/fonts/empty.f14\n")
	      == 0);
	CHECK(st_settings_reload() == 0);
	CHECK(st_settings_font_count() == 1);
	CHECK(strcmp(st_settings_font_at(0)->name, "First") == 0);
	CHECK(st_settings_font_at(0)->path[ST_SETTINGS_FONT_8X8] == NULL);
	CHECK(st_settings_font_name_valid("Printable: name"));
	CHECK(!st_settings_font_name_valid(""));
	CHECK(!st_settings_font_name_valid(" leading"));
	CHECK(!st_settings_font_name_valid("trailing "));
	CHECK(!st_settings_font_name_valid("bad[name"));
	CHECK(!st_settings_font_name_valid("non\x7fprintable"));
	st_settings_font_draft_init(&first);
	st_settings_font_draft_init(&second);
	CHECK(st_settings_font_draft_open(&first) == 0);
	CHECK(st_settings_font_draft_open(&second) == 0);
	CHECK(st_settings_font_draft_insert(&first, 1, "Second") == 0);
	CHECK(st_settings_font_draft_insert(&first, 2, "sEcOnD") < 0);
	CHECK(st_settings_font_draft_count(&first) == 2);
	CHECK(st_settings_font_draft_count(&second) == 1);
	CHECK(st_settings_font_draft_set_path(&first, 1, ST_SETTINGS_FONT_8X16, "/fonts/not-yet-validated.bin")
	      == 0);
	st_settings.scrollback_lines = 456;
	st_settings_init(&stale);
	CHECK(st_settings_copy(&stale, &st_settings));
	CHECK(rewrite_value(path, "OutputMode", 4) == 0);
	CHECK(st_settings_font_draft_save(&first) == 0);
	CHECK(st_settings.scrollback_lines == 456);
	CHECK(st_settings_font_count() == 2);
	CHECK(strcmp(st_settings_font_at(1)->name, "Second") == 0);
	CHECK(read_document(path, &document) == 0);
	sync = ini_document_find_section(document, "SyncTERM");
	CHECK(ini_section_get_int64(sync, "OutputMode", 0) == 4);
	CHECK(ini_section_get_int64(sync, "ScrollBackLines", 0) == 123);
	CHECK(strcmp(ini_section_get_string(sync, "Unknown", ""), "preserve") == 0);
	CHECK(ini_document_find_section(document, "Font:") == NULL);
	{
		size_t font_sections = 0;

		for (size_t i = 0; i < ini_document_section_count(document); ++i) {
			if (strncmp(ini_section_name(ini_document_section_at(document, i)), "Font:", 5) == 0)
				font_sections++;
		}
		CHECK(font_sections == 2);
	}
	CHECK(strcmp(ini_section_get_string(ini_document_find_section(document, "Font:Second"), "Path8x16", ""),
		  "/fonts/not-yet-validated.bin")
	      == 0);
	ini_document_free(&document);
	document = NULL;
	CHECK(st_settings_save_value(&stale) == 0);
	st_settings_dispose(&stale);
	CHECK(read_document(path, &document) == 0);
	sync = ini_document_find_section(document, "SyncTERM");
	CHECK(ini_section_get_int64(sync, "OutputMode", 0) == 4);
	CHECK(ini_section_get_int64(sync, "ScrollBackLines", 0) == 456);
	CHECK(ini_document_find_section(document, "Font:Second") != NULL);
	ini_document_free(&document);
	document = NULL;
	CHECK(st_settings_font_draft_rename(&first, 1, "Unsaved") == 0);
	CHECK(st_settings_font_draft_reload(&first) == 0);
	CHECK(strcmp(st_settings_font_draft_at(&first, 1)->name, "Second") == 0);
	CHECK(st_settings.scrollback_lines == 456);
	CHECK(st_settings_font_draft_rename(&first, 1, "Local") == 0);
	CHECK(write_text(path,
		  "[SyncTERM]\nScrollBackLines=123\n[Font:Remote]\n"
		  "Path8x16=/fonts/remote.f16\n")
	      == 0);
	CHECK(st_settings_font_draft_save(&first) == IO_ERROR_CONFLICT);
	CHECK(strcmp(st_settings_font_draft_at(&first, 1)->name, "Local") == 0);
	CHECK(read_document(path, &document) == 0);
	CHECK(ini_document_find_section(document, "Font:Remote") != NULL);
	CHECK(ini_document_find_section(document, "Font:Local") == NULL);
	ini_document_free(&document);
	CHECK(fs_remove_file(path) == 0);
	CHECK(fs_create_directory(path) == 0);
	CHECK(st_settings_font_draft_save(&first) < 0);
	CHECK(strcmp(st_settings_font_draft_at(&first, 1)->name, "Local") == 0);
	CHECK(fs_remove_directory(path) == 0);
	st_settings_font_draft_dispose(&second);
	st_settings_font_draft_dispose(&first);
	return 0;
}

static int
test_classic_color_bounds(const char *path)
{
	ini_document_t *document = NULL;
	ini_section_t  *classic;

	CHECK(write_text(path,
		  "[ClassicTheme]\n"
		  "FrameColour=1000000\nTextColour=16\n"
		  "BackgroundColour=1000000\nInverseColour=8\n"
		  "LightbarColour=17\nLightbarBackgroundColour=9\n"
		  "[UIFC]\nFrameColour=Red\nBackgroundColour=Green\n")
	      == 0);
	CHECK(st_settings_reload() == 0);
	CHECK(st_settings.theme_frame_color == 16);
	CHECK(st_settings.theme_text_color == 16);
	CHECK(st_settings.theme_background_color == 8);
	CHECK(st_settings.theme_inverse_color == 8);
	CHECK(st_settings.theme_lightbar_color == 16);
	CHECK(st_settings.theme_lightbar_background_color == 8);
	st_settings.theme_frame_color               = UINT_MAX;
	st_settings.theme_text_color                = UINT_MAX;
	st_settings.theme_background_color          = UINT_MAX;
	st_settings.theme_inverse_color             = UINT_MAX;
	st_settings.theme_lightbar_color            = UINT_MAX;
	st_settings.theme_lightbar_background_color = UINT_MAX;
	CHECK(st_settings_save() == 0);
	CHECK(read_document(path, &document) == 0);
	classic = ini_document_find_section(document, "ClassicTheme");
	CHECK(classic != NULL);
	CHECK(strcmp(ini_section_get_string(classic, "FrameColour", ""), "Default") == 0);
	CHECK(strcmp(ini_section_get_string(classic, "TextColour", ""), "Default") == 0);
	CHECK(strcmp(ini_section_get_string(classic, "BackgroundColour", ""), "Default") == 0);
	CHECK(strcmp(ini_section_get_string(classic, "InverseColour", ""), "Default") == 0);
	CHECK(strcmp(ini_section_get_string(classic, "LightbarColour", ""), "Default") == 0);
	CHECK(strcmp(ini_section_get_string(classic, "LightbarBackgroundColour", ""), "Default") == 0);
	ini_document_free(&document);
	CHECK(st_settings_reload() == 0);
	return 0;
}

static int
test_classic_per_key_fallback(const char *path)
{
	ini_document_t *document = NULL;
	ini_section_t  *classic;

	CHECK(write_text(path,
		  "[ClassicTheme]\nFrameColour=Blue\nTextColour=invalid\n"
		  "BackgroundColour=LightGray\n"
		  "[UIFC]\nTextColour=Red\nInverseColour=Cyan\n"
		  "LightbarColour=Yellow\nLightbarBackgroundColour=Brown\n")
	      == 0);
	CHECK(st_settings_reload() == 0);
	CHECK(st_settings.theme_frame_color == 1);
	CHECK(st_settings.theme_text_color == 16);
	CHECK(st_settings.theme_background_color == 7);
	CHECK(st_settings.theme_inverse_color == 3);
	CHECK(st_settings.theme_lightbar_color == 14);
	CHECK(st_settings.theme_lightbar_background_color == 6);
	CHECK(st_settings_save() == 0);
	CHECK(read_document(path, &document) == 0);
	CHECK(ini_document_find_section(document, "UIFC") == NULL);
	classic = ini_document_find_section(document, "ClassicTheme");
	CHECK(classic != NULL);
	CHECK(strcmp(ini_section_get_string(classic, "FrameColour", ""), "Blue") == 0);
	CHECK(strcmp(ini_section_get_string(classic, "TextColour", ""), "Default") == 0);
	CHECK(strcmp(ini_section_get_string(classic, "BackgroundColour", ""), "LightGray") == 0);
	CHECK(strcmp(ini_section_get_string(classic, "InverseColour", ""), "Cyan") == 0);
	CHECK(strcmp(ini_section_get_string(classic, "LightbarColour", ""), "Yellow") == 0);
	CHECK(strcmp(ini_section_get_string(classic, "LightbarBackgroundColour", ""), "Brown") == 0);
	ini_document_free(&document);
	return 0;
}

static int
test_classic_external_migration(const char *path)
{
	ini_document_t *document = NULL;
	ini_section_t  *classic;
	ini_section_t  *legacy;

	CHECK(write_text(path, "[UIFC]\nTextColour=Red\n") == 0);
	CHECK(st_settings_reload() == 0);
	CHECK(write_text(path, "[UIFC]\nTextColour=Green\n") == 0);
	CHECK(st_settings_save() == 0);
	CHECK(read_document(path, &document) == 0);
	CHECK(ini_document_find_section(document, "UIFC") == NULL);
	classic = ini_document_find_section(document, "ClassicTheme");
	CHECK(classic != NULL);
	CHECK(strcmp(ini_section_get_string(classic, "TextColour", ""), "Green") == 0);
	ini_document_free(&document);

	CHECK(write_text(path, "[UIFC]\nTextColour=Red\n") == 0);
	CHECK(st_settings_reload() == 0);
	st_settings.theme_text_color = 1;
	CHECK(write_text(path, "[UIFC]\nTextColour=Green\n") == 0);
	CHECK(st_settings_save() == IO_ERROR_CONFLICT);
	CHECK(read_document(path, &document) == 0);
	CHECK(ini_document_find_section(document, "ClassicTheme") == NULL);
	legacy = ini_document_find_section(document, "UIFC");
	CHECK(legacy != NULL);
	CHECK(strcmp(ini_section_get_string(legacy, "TextColour", ""), "Green") == 0);
	ini_document_free(&document);
	return 0;
}

static int
test_recent_emoji(const struct st_app_paths *paths)
{
	const char *path  = paths->settings_file;
	const char *grin  = "\xf0\x9f\x98\x80";
	const char *smile = "\xf0\x9f\x98\x83";
	CHECK(write_text(path,
		  "[SyncTERM]\nScrollBackLines=7\nUnknown=keep\n"
		  "[RecentEmoji]\n1=\xf0\x9f\x98\x80\n2=invalid\n3=\xf0\x9f\x98\x80\n4=\xf0\x9f\x98\x83\n")
	      == 0);
	CHECK(st_settings_load(paths) == 0);
	CHECK(st_settings_recent_emoji_count() == 2);
	CHECK(strcmp(st_settings_recent_emoji_at(0), grin) == 0);
	CHECK(st_settings_remember_emoji(smile, false) == 0);
	CHECK(strcmp(st_settings_recent_emoji_at(0), smile) == 0);
	/* Safe/session-only use must not change the file's ordering. */
	CHECK(st_settings_reload() == 0);
	CHECK(strcmp(st_settings_recent_emoji_at(0), grin) == 0);
	CHECK(st_settings_remember_emoji(smile, true) == 0);
	/* A different instance writes a new recent and an unrelated setting. */
	CHECK(write_text(path,
		  "[SyncTERM]\nScrollBackLines=77\nUnknown=other\n"
		  "[RecentEmoji]\n1=\xf0\x9f\x98\x84\n2=\xf0\x9f\x98\x80\n")
	      == 0);
	CHECK(st_settings_remember_emoji(smile, true) == 0);
	CHECK(st_settings_recent_emoji_count() == 3);
	CHECK(strcmp(st_settings_recent_emoji_at(0), smile) == 0);
	CHECK(strcmp(st_settings_recent_emoji_at(1), "\xf0\x9f\x98\x84") == 0);
	st_settings.confirm_close = false;
	CHECK(st_settings_save() == 0);
	CHECK(st_settings_reload() == 0 && st_settings.scrollback_lines == 77);
	CHECK(strcmp(st_settings_recent_emoji_at(0), smile) == 0);
	for (size_t i = 0; i < 40; i++)
		CHECK(st_settings_remember_emoji(st_emoji_entries[i].text, false) == 0);
	CHECK(st_settings_recent_emoji_count() == 32);
	CHECK(st_settings_recent_emoji_at(32) == NULL);
	CHECK(strcmp(st_settings_recent_emoji_at(0), st_emoji_entries[39].text) == 0);
	CHECK(st_settings_remember_emoji(st_emoji_entries[39].text, true) == 0);
	CHECK(st_settings_reload() == 0 && st_settings_recent_emoji_count() == 32);
	CHECK(strcmp(st_settings_recent_emoji_at(0), st_emoji_entries[39].text) == 0);
	CHECK(st_settings_remember_emoji("not emoji", true) == IO_ERROR_INVALID_ARGUMENT);
	/* A real read/write failure retains the new in-memory entry. */
	CHECK(fs_remove_file(path) == 0);
	CHECK(fs_create_directory(path) == 0);
	CHECK(st_settings_remember_emoji(grin, true) != 0);
	CHECK(strcmp(st_settings_recent_emoji_at(0), grin) == 0);
	CHECK(fs_remove_directory(path) == 0);
	CHECK(write_text(path, "[SyncTERM]\nUnknown=other\n") == 0);
	return 0;
}

int
main(void)
{
	static const char initial[] =
	    "; keep this\n[SyncTERM]\nScrollBackLines=100\nUnknown=preserve\n"
	    "ListPath=https://example.invalid/system.lst\n"
	    "AudioModes=0\nMidiModes=ALSA|libADLMIDI\n"
	    "ScreenMode=Amiga640x400\n"
	    "SortOrder=29,3,1\nActiveSortProfile=Recent\n"
	    "[WebLists]\nOne=https://example.invalid/one.lst\n"
	    "[SortProfiles]\nName=29,1\nRecent=29,3,1\n"
	    "[Font:Custom VGA]\nPath8x16=/fonts/custom.f16\n"
	    "[Font:Tall]\nPath12x20=/fonts/tall.f20\n";
	struct st_app_paths paths = {0};
	char                settings_path[sizeof(ST_SETTINGS_TEST_DIRECTORY) + 32];
	char                list_path[sizeof(ST_SETTINGS_TEST_DIRECTORY) + 32];
	char                cache_path[sizeof(ST_SETTINGS_TEST_DIRECTORY) + 32];
	char                system_path[sizeof(ST_SETTINGS_TEST_DIRECTORY) + 64];
	FILE               *stream;
	char               *serialized = NULL;
	size_t              size       = 0;
	ini_document_t     *document   = NULL;

	(void)snprintf(settings_path, sizeof(settings_path), "%s/settings.ini", ST_SETTINGS_TEST_DIRECTORY);
	(void)snprintf(list_path, sizeof(list_path), "%s/personal.lst", ST_SETTINGS_TEST_DIRECTORY);
	(void)snprintf(cache_path, sizeof(cache_path), "%s/cache", ST_SETTINGS_TEST_DIRECTORY);
	(void)snprintf(system_path, sizeof(system_path), "%s/cache/System List.lst", ST_SETTINGS_TEST_DIRECTORY);
	CHECK(fs_create_directories(ST_SETTINGS_TEST_DIRECTORY) == 0);
	CHECK(fs_open(&stream, settings_path, "wb") == 0);
	CHECK(fwrite(initial, 1, sizeof(initial) - 1, stream) == sizeof(initial) - 1);
	CHECK(fclose(stream) == 0);
	paths.settings_file          = settings_path;
	paths.personal_list          = list_path;
	paths.cache_directory        = cache_path;
	paths.system_cache_directory = cache_path;
	paths.cached_system_list     = system_path;
	paths.download_directory     = ST_SETTINGS_TEST_DIRECTORY;
	paths.personal_list_overridden = true;
	CHECK(st_settings_load(&paths) == 0);
	CHECK(!st_settings.download_system_list && !strcmp(st_settings.list_path, list_path));
	CHECK(st_settings_save() == 0 && st_settings_reload() == 0);
	CHECK(!st_settings.download_system_list && !strcmp(st_settings.list_path, list_path));
	CHECK(!strcmp(st_settings.stored_list_path, "https://example.invalid/system.lst"));
	paths.personal_list_overridden = false;
	CHECK(st_settings_load(&paths) == 0);
	CHECK(st_settings.scrollback_lines == 100);
	CHECK(st_settings.startup_mode == 31);
	CHECK(st_settings.audio_output_modes == 0 && st_settings.midi_output_modes == 5);
	CHECK(st_settings.prompt_save);
	CHECK(!st_settings.require_system_passwords && !st_settings.prefer_system_passwords);
	CHECK(st_settings.color_emoji);
	CHECK(st_settings.atari_st_key_clicks);
	CHECK(st_settings.download_system_list);
	CHECK(strcmp(st_settings.stored_list_path, "https://example.invalid/system.lst") == 0);
	CHECK(strcmp(st_settings.list_path, system_path) == 0);
	CHECK(st_settings_web_download_count() == 1);
	CHECK(st_settings_sort_profile_count() == 2);
	CHECK(st_settings_active_sort_profile() == 1);
	CHECK(strcmp(st_settings.sort_order, "29,3,1") == 0);
	CHECK(strcmp(st_settings_sort_profile_at(1)->name, "Recent") == 0);
	CHECK(st_settings_font_count() == 2);
	CHECK(strcmp(st_settings_font_at(0)->name, "Custom VGA") == 0);
	CHECK(strcmp(st_settings_font_at(0)->path[ST_SETTINGS_FONT_8X16], "/fonts/custom.f16") == 0);
	CHECK(st_settings_font_at(0)->path[ST_SETTINGS_FONT_8X8] == NULL);
	CHECK(strcmp(st_settings_font_at(1)->path[ST_SETTINGS_FONT_12X20], "/fonts/tall.f20") == 0);
	st_settings.startup_mode = ST_SCREEN_MODE_CGA_80X25;
	CHECK(st_settings_save() == 0);
	st_settings.prefer_system_passwords = true;
	CHECK(st_settings_save() == 0 && st_settings_reload() == 0);
	CHECK(st_settings.prefer_system_passwords && !st_settings.require_system_passwords);
	st_settings.prefer_system_passwords = false;
	st_settings.require_system_passwords = true;
	CHECK(st_settings_save() == 0 && st_settings_reload() == 0);
	CHECK(!st_settings.prefer_system_passwords && st_settings.require_system_passwords);
	CHECK(read_document(settings_path, &document) == 0);
	CHECK(strcmp(ini_section_get_string(ini_document_find_section(document, "SyncTERM"), "ScreenMode", ""),
		  "CGA80x25")
	      == 0);
	ini_document_free(&document);
	CHECK(st_settings_load(&paths) == 0 && st_settings.startup_mode == ST_SCREEN_MODE_CGA_80X25);
	st_settings.startup_mode = ST_SCREEN_MODE_AMIGA_640X400;
	CHECK(st_settings_save() == 0);
	{
		double installed_scaling = st_settings.scaling_factor;

		CHECK(st_settings_persist_scaling_factor(0.5) == IO_ERROR_INVALID_ARGUMENT);
		CHECK(st_settings_persist_scaling_factor(2.5) == 0);
		CHECK(st_settings.scaling_factor == installed_scaling);
		CHECK(read_document(settings_path, &document) == 0);
		CHECK(ini_section_get_double(ini_document_find_section(document, "SyncTERM"), "ScalingFactor", 0.0)
		      == 2.5);
		CHECK(
		    strcmp(ini_section_get_string(ini_document_find_section(document, "SyncTERM"), "Unknown", ""),
			"preserve")
		    == 0);
		ini_document_free(&document);
	}
	CHECK(st_settings_web_download_append("Two", "https://example.invalid/two.lst") == 0);
	CHECK(st_settings_web_download_set(0, "First", "https://example.invalid/first.lst") == 0);
	CHECK(st_settings_web_download_move(1, 0) == 0);
	CHECK(strcmp(st_settings_web_download_at(0)->name, "Two") == 0);
	CHECK(st_settings_sort_profile_select(0) == 0);
	CHECK(st_settings_sort_profile_update(0, "Alphabetical", "29,1") == 0);
	{
		struct st_settings_font_draft draft;

		st_settings_font_draft_init(&draft);
		CHECK(st_settings_font_draft_open(&draft) == 0);
		CHECK(st_settings_font_draft_rename(&draft, 0, "Renamed VGA") == 0);
		CHECK(st_settings_font_draft_set_path(&draft, 0, ST_SETTINGS_FONT_8X8, "/fonts/custom.f8") == 0);
		CHECK(st_settings_font_draft_remove(&draft, 1) == 0);
		CHECK(st_settings_font_draft_save(&draft) == 0);
		st_settings_font_draft_dispose(&draft);
	}
	st_settings.scrollback_lines = 200;
	CHECK(rewrite_value(settings_path, "OutputMode", 4) == 0);
	CHECK(st_settings_save() == 0);
	CHECK(fs_open(&stream, settings_path, "rb") == 0);
	CHECK(ini_document_read(&document, stream) == 0);
	CHECK(fclose(stream) == 0);
	CHECK(ini_section_get_int64(ini_document_find_section(document, "SyncTERM"), "ScrollBackLines", 0) == 200);
	CHECK(strcmp(ini_section_get_string(ini_document_find_section(document, "SyncTERM"), "ScreenMode", ""),
		  "Amiga640x400")
	      == 0);
	CHECK(ini_section_get_int64(ini_document_find_section(document, "SyncTERM"), "OutputMode", 0) == 4);
	CHECK(
	    ini_section_get_double(ini_document_find_section(document, "SyncTERM"), "ScalingFactor", 0.0) == 2.5);
	CHECK(strcmp(ini_section_get_string(ini_document_find_section(document, "SyncTERM"), "SortOrder", ""),
		  "29,1")
	      == 0);
	CHECK(strcmp(ini_section_get_string(ini_document_find_section(document, "SyncTERM"), "ActiveSortProfile",
			 ""),
		  "Alphabetical")
	      == 0);
	CHECK(
	    strcmp(ini_section_get_string(ini_document_find_section(document, "SortProfiles"), "Alphabetical", ""),
		"29,1")
	    == 0);
	CHECK(ini_document_find_section(document, "Font:Custom VGA") == NULL);
	CHECK(ini_document_find_section(document, "Font:Tall") == NULL);
	CHECK(
	    strcmp(ini_section_get_string(ini_document_find_section(document, "Font:Renamed VGA"), "Path8x8", ""),
		"/fonts/custom.f8")
	    == 0);
	CHECK(
	    strcmp(ini_section_get_string(ini_document_find_section(document, "Font:Renamed VGA"), "Path8x16", ""),
		"/fonts/custom.f16")
	    == 0);
	CHECK(ini_document_serialize(document, &serialized, &size) == 0);
	CHECK(strstr(serialized, "; keep this") != NULL);
	CHECK(strstr(serialized, "Unknown=preserve") != NULL);
	CHECK(strstr(serialized, "Two=https://example.invalid/two.lst") != NULL);
	CHECK(strstr(serialized, "First=https://example.invalid/first.lst") != NULL);
	free(serialized);
	ini_document_free(&document);
	{
		struct st_settings candidate;
		bool               old_confirm = st_settings.confirm_close;

		st_settings_init(&candidate);
		CHECK(st_settings_copy(&candidate, &st_settings));
		candidate.confirm_close       = !old_confirm;
		candidate.color_emoji         = false;
		candidate.atari_st_key_clicks = false;
		CHECK(st_settings.confirm_close == old_confirm);
		CHECK(st_settings_save_value(&candidate) == 0);
		CHECK(st_settings.confirm_close == !old_confirm);
		CHECK(!st_settings.color_emoji);
		CHECK(!st_settings.atari_st_key_clicks);
		CHECK(read_document(settings_path, &document) == 0);
		CHECK(ini_section_get_bool(ini_document_find_section(document, "SyncTERM"), "ConfirmClose",
			  old_confirm)
		      == !old_confirm);
		CHECK(!ini_section_get_bool(ini_document_find_section(document, "SyncTERM"), "AtariSTKeyClicks",
		    true));
		ini_document_free(&document);
		CHECK(st_settings_reload() == 0);
		CHECK(!st_settings.atari_st_key_clicks);
		candidate.confirm_close = old_confirm;
		st_settings_install(&candidate);
		CHECK(st_settings.confirm_close == old_confirm);
		st_settings_dispose(&candidate);
	}

	st_settings.scrollback_lines = 300;
	CHECK(rewrite_value(settings_path, "ScrollBackLines", 400) == 0);
	CHECK(st_settings_save() == IO_ERROR_CONFLICT);
	st_settings_shutdown();
	CHECK(fs_open(&stream, settings_path, "wb") == 0);
	CHECK(fputs("[SyncTERM]\nSortOrder=29,3,1\n", stream) >= 0);
	CHECK(fclose(stream) == 0);
	CHECK(st_settings_load(&paths) == 0);
	CHECK(st_settings_sort_profile_count() == 4);
	CHECK(st_settings_active_sort_profile() == 1);
	CHECK(strcmp(st_settings_sort_profile_at(1)->name, "Last Connected") == 0);
	st_settings_shutdown();
	CHECK(fs_open(&stream, settings_path, "wb") == 0);
	CHECK(fputs("[SyncTERM]\nSortOrder=\nActiveSortProfile=\n"
		    "[SortProfiles]\nOnly=1\n",
		  stream)
	      >= 0);
	CHECK(fclose(stream) == 0);
	CHECK(st_settings_load(&paths) == 0);
	CHECK(strcmp(st_settings.sort_order, "") == 0);
	CHECK(st_settings_sort_profile_count() == 1);
	CHECK(st_settings_active_sort_profile() == 0);
	CHECK(write_text(settings_path, "[SyncTERM]\nBlockyScaling=false\nExternalScaling=false\n") == 0);
	CHECK(st_settings_reload() == 0 && st_settings_scaler(&st_settings) == ST_SCALER_POINTY);
	CHECK(write_text(settings_path,
		  "[SyncTERM]\nScalingMode=3\nOpenGLBezel=true\nOpenGLPreset=crt/crt-royale.slangp\n"
		  "OpenGLParameters: \"other.slangp:GAIN=1\\ncrt/crt-royale.slangp:GAIN=0.5 BLACK=-1\"\n")
	      == 0);
	CHECK(st_settings_reload() == 0 && st_settings_scaler(&st_settings) == ST_SCALER_OPENGL);
	struct st_settings scaler;
	st_settings_init(&scaler);
	CHECK(st_settings_copy(&scaler, &st_settings));
	CHECK(strcmp(scaler.gl_preset, "crt/crt-royale.slangp") == 0);
	st_settings_set_scaler(&scaler, ST_SCALER_EXTERNAL);
	CHECK(st_settings_save_value(&scaler) == 0);
	CHECK(st_settings_reload() == 0 && st_settings_scaler(&st_settings) == ST_SCALER_EXTERNAL);
	CHECK(st_settings.gl_bezel && scaler.gl_bezel);
	CHECK(strcmp(st_settings.gl_preset, scaler.gl_preset) == 0);
	CHECK(st_settings.gl_parameters && scaler.gl_parameters
	      && st_settings.gl_parameters != scaler.gl_parameters);
	CHECK(strcmp(st_settings.gl_parameters, scaler.gl_parameters) == 0);
	char *parameters = NULL;
	CHECK(st_settings_gl_parameters(&scaler, &parameters) == 0);
	CHECK(parameters && !strcmp(parameters, "GAIN=0.5 BLACK=-1"));
	free(parameters);
	st_settings_dispose(&scaler);
	int failure = test_main_ui(settings_path);
	failure += test_font_draft(settings_path);
	failure += test_classic_color_bounds(settings_path);
	failure += test_classic_per_key_fallback(settings_path);
	failure += test_classic_external_migration(settings_path);
	failure += test_recent_emoji(&paths);
	st_settings_shutdown();
	(void)fs_remove_file(settings_path);
	(void)fs_remove_file(list_path);
	{
		char lock_path[sizeof(settings_path) + 8];
		(void)snprintf(lock_path, sizeof(lock_path), "%s.lock", settings_path);
		(void)fs_remove_file(lock_path);
	}
	(void)fs_remove_directory(ST_SETTINGS_TEST_DIRECTORY);
	return failure;
}
