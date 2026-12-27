/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "filesystem.h"
#include "io_error.h"
#include "path.h"
#include "st_app_paths.h"
#include "st_bbs_list_internal.h"
#include "st_settings.h"
#include "string_compat.h"

#ifndef ST_BBS_TEST_DIRECTORY
 #error "ST_BBS_TEST_DIRECTORY is required"
#endif

#define CHECK(e)                                                                        \
	do {                                                                            \
		if (!(e)) {                                                             \
			fprintf(stderr, "failed: %s:%d: %s\n", __FILE__, __LINE__, #e); \
			return 1;                                                       \
		}                                                                       \
	} while (0)

static int
write_text(const char *path, const char *text)
{
	FILE *stream;
	int   status = fs_open(&stream, path, "wb");
	if (status < 0)
		return status;
	if (fwrite(text, 1, strlen(text), stream) != strlen(text))
		status = IO_ERROR_IO;
	if (fclose(stream) != 0 && status == 0)
		status = IO_ERROR_IO;
	return status;
}

static bool
file_contains(const char *path, const char *text)
{
	char   buffer[8192];
	FILE  *stream;
	size_t size;
	bool   okay;

	if (fs_open(&stream, path, "rb") != 0)
		return false;
	size         = fread(buffer, 1, sizeof(buffer) - 1, stream);
	okay         = !ferror(stream) && fclose(stream) == 0;
	buffer[size] = '\0';
	return okay && strstr(buffer, text) != NULL;
}

static int
copy_named(struct st_profile *result, const st_bbs_list_t *list, const char *name)
{
	const struct st_bbs_entry *entry = st_bbs_list_find(list, name);
	return entry != NULL && st_profile_copy(result, entry->profile) ? 0 : -1;
}

static int
check_complete_profile_roundtrip(void)
{
	for (unsigned nondefault = 0; nondefault < 2; ++nondefault) {
		ini_document_t   *document = NULL;
		struct st_profile source, result;
		st_profile_init(&source);
		strcpy(source.name, "Roundtrip");
		if (nondefault) {
#define PROFILE_TEXT(member, value) strcpy(source.member, value)
			PROFILE_TEXT(address, "bbs.example");
			PROFILE_TEXT(username, "guest");
			PROFILE_TEXT(password, "secret");
			PROFILE_TEXT(system_password, "system");
			PROFILE_TEXT(font, "Codepage 850 Multilingual Latin I");
			PROFILE_TEXT(comment, "field coverage");
			PROFILE_TEXT(wren_scripts, "one,two");
			PROFILE_TEXT(dmodem_init, "ATX3+MS=CLEAR");
			source.voipms_route = ST_VOIPMS_ROUTE_PREMIUM;
			PROFILE_TEXT(tls_psk_identity, "identity");
			PROFILE_TEXT(tls_psk, "0123");
			PROFILE_TEXT(terminal_name, "ansi");
#undef PROFILE_TEXT
			source.download_directory      = strdup("downloads");
			source.upload_directory        = strdup("uploads");
			source.log_path                = strdup("session.log");
			source.tls_trusted_certificate = strdup("trusted.pem");
			source.tls_client_certificate  = strdup("client.pem");
			source.tls_client_key          = strdup("client.key");
			CHECK(source.download_directory && source.upload_directory && source.log_path
			      && source.tls_trusted_certificate && source.tls_client_certificate
			      && source.tls_client_key);
			source.added              = 1700000000;
			source.connected          = 1700000001;
			source.calls              = UINT32_MAX;
			source.bps_rate           = UINT32_MAX;
			source.sort_order         = -123;
			source.connection_type    = ST_CONNECTION_TELNET_TLS;
			source.screen_mode        = ST_SCREEN_MODE_PRESTEL;
			source.encoding           = ST_PROFILE_ENCODING_UTF8;
			source.transfer_log_level = ST_PROFILE_LOG_DEBUG;
			source.protocol_log_level = ST_PROFILE_LOG_INFO;
			source.cterm_log_level    = ST_PROFILE_LOG_DEBUG;
			source.music              = ST_PROFILE_MUSIC_ALL;
			source.address_family     = ST_ADDRESS_FAMILY_HAPPY_EYEBALLS;
			source.graphics_mode      = ST_GRAPHICS_RIP_3;
			source.disabled_door_detection = ST_DOOR_DETECT_OOII | ST_DOOR_DETECT_MK;
			source.amiga_font_size    = 12;
			(void)strcpy(source.amiga_font, "Ruby.font");
			source.flow_control         = ST_PROFILE_FLOW_NONE;
			source.tls_psk_version      = ST_TLS_VERSION_1_2;
			source.tls_version_floor    = ST_TLS_VERSION_1_2;
			source.parity               = ST_PROFILE_PARITY_ODD;
			source.port                 = 992;
			source.stop_bits            = 2;
			source.data_bits            = 7;
			source.palette_size         = 2;
			source.palette[0]           = 0x123456;
			source.palette[1]           = 0xabcdef;
			source.ssh_fingerprint_size = 32;
			memset(source.ssh_fingerprint, 0xa5, 32);
			source.no_aspect_correction = true;
			source.auto_detect_multi_punter = false;
			source.commodore_background = 13;
			source.hide_status = source.hide_popups = source.force_lcf = true;
			source.yellow_is_yellow = source.sftp_public_key = true;
			source.ssh_allow_aes128_cbc = source.ssh_accept_early_data = true;
			source.local_echo = true;
			source.telnet_no_binary = source.defer_telnet_negotiation = true;
			source.telnet_force_binary                               = true;
			source.expand_lf                                          = true;
			source.append_log = source.tls_trust_web_pki = false;
		}
		CHECK(ini_document_create(&document) == 0);
		CHECK(st_bbs_encode_profile(ini_document_root(document), &source, false) == 0);
		CHECK(strcmp(ini_section_find(ini_document_root(document), "LocalEcho"), source.local_echo ? "On" : "Off") == 0);
		CHECK(st_bbs_decode_profile(&result, ini_document_root(document), source.name, false, "default") == 0);
#define NUMBER(member) CHECK(result.member == source.member)
		NUMBER(added);
		NUMBER(connected);
		NUMBER(calls);
		NUMBER(bps_rate);
		NUMBER(sort_order);
		NUMBER(connection_type);
		NUMBER(source);
		NUMBER(identifier);
		NUMBER(screen_mode);
		NUMBER(encoding);
		NUMBER(transfer_log_level);
		NUMBER(protocol_log_level);
		NUMBER(cterm_log_level);
		NUMBER(amiga_font_size);
		NUMBER(music);
		NUMBER(address_family);
		NUMBER(graphics_mode);
		NUMBER(disabled_door_detection);
		NUMBER(flow_control);
		NUMBER(tls_psk_version);
		NUMBER(tls_version_floor);
		NUMBER(parity);
		NUMBER(palette_size);
		NUMBER(port);
		NUMBER(stop_bits);
		NUMBER(data_bits);
		NUMBER(ssh_fingerprint_size);
		NUMBER(hide_status);
		NUMBER(append_log);
		NUMBER(hide_popups);
		NUMBER(auto_detect_multi_punter);
		NUMBER(commodore_background);
		NUMBER(no_aspect_correction);
		NUMBER(force_lcf);
		NUMBER(yellow_is_yellow);
		NUMBER(sftp_public_key);
		NUMBER(ssh_allow_aes128_cbc);
		NUMBER(ssh_accept_early_data);
		NUMBER(local_echo);
		NUMBER(telnet_no_binary);
		NUMBER(telnet_force_binary);
		NUMBER(defer_telnet_negotiation);
		NUMBER(tls_trust_web_pki);
		NUMBER(expand_lf);
#undef NUMBER
#define STRING(member) CHECK(strcmp(result.member, source.member) == 0)
		STRING(name);
		STRING(address);
		STRING(username);
		STRING(password);
		STRING(system_password);
		STRING(font);
		STRING(amiga_font);
		STRING(ghost_program);
		STRING(comment);
		STRING(wren_scripts);
		STRING(dmodem_init);
		CHECK(result.voipms_route == source.voipms_route);
		STRING(tls_psk_identity);
		STRING(tls_psk);
		STRING(terminal_name);
#undef STRING
#define PATH(member) \
	CHECK(strcmp(result.member == NULL ? "" : result.member, source.member == NULL ? "" : source.member) == 0)
		PATH(download_directory);
		PATH(upload_directory);
		PATH(log_path);
		PATH(tls_trusted_certificate);
		PATH(tls_client_certificate);
		PATH(tls_client_key);
#undef PATH
		CHECK(
		    memcmp(source.palette, result.palette, source.palette_size * sizeof(source.palette[0])) == 0);
		CHECK(memcmp(source.ssh_fingerprint, result.ssh_fingerprint, source.ssh_fingerprint_size) == 0);
		st_profile_dispose(&source);
		st_profile_dispose(&result);
		ini_document_free(&document);
	}
	return 0;
}

static int
check_graphics_codec(void)
{
	static const char *const names[] = {"Off", "RIPv1", "RIPv3", "SkyPix (Kick 1.3)", "SkyPix (Kick 3.1)",
	    "IGS (2.21)", "BIG (1.03)", "DDO F/X 2.0", "Turbo56K (C64)"};
	for (int mode = 0; mode <= ST_GRAPHICS_TURBO56K; ++mode) {
		ini_document_t   *document = NULL;
		struct st_profile profile, decoded;
		st_profile_init(&profile);
		profile.graphics_mode = mode;
		CHECK(ini_document_create(&document) == 0);
		ini_section_t *section = ini_document_root(document);
		CHECK(ini_section_set_string(section, "RIP", "RIPv1", &ini_default_style) == 0);
		CHECK(st_bbs_decode_profile(&decoded, section, "Graphics", false, NULL) == 0);
		CHECK(decoded.graphics_mode == ST_GRAPHICS_RIP_1);
		st_profile_dispose(&decoded);
		CHECK(ini_section_set_string(section, "Graphics", names[mode], &ini_default_style) == 0);
		CHECK(st_bbs_decode_profile(&decoded, section, "Graphics", false, NULL) == 0);
		CHECK(decoded.graphics_mode == mode);
		st_profile_dispose(&decoded);
		CHECK(st_bbs_encode_profile(section, &profile, false) == 0);
		CHECK(!ini_section_has_key(section, "RIP"));
		CHECK(strcmp(ini_section_get_string(section, "Graphics", ""), names[mode]) == 0);
		st_profile_dispose(&profile);
		ini_document_free(&document);
	}
	return 0;
}

static int
check_custom_modes(const struct st_app_paths *base)
{
	const char *path = ST_BBS_TEST_DIRECTORY "/custom-modes.lst";
	struct st_app_paths paths = *base;
	paths.personal_list = (char *)path;
	st_bbs_list_t *first = NULL, *second = NULL;
	struct st_profile local, stale;
	st_profile_init(&local);
	st_profile_init(&stale);
	CHECK(write_text(path, "CustomScreenMode=92,32,14,7,4\n[Legacy]\nScreenMode=Custom\n"
		    "[Invalid]\nCustomScreenMode=80,25,8,broken,4\n"
		    "[Empty Field]\nCustomScreenMode=80,,25,8,4,3\n"
		    "[Out of range]\nCustomScreenMode=80,25,8,4,2147483648\n") == 0);
	CHECK(st_bbs_list_open(&first, &paths, NULL, 0) == 0);
	CHECK(st_bbs_list_open(&second, &paths, NULL, 0) == 0);
	CHECK(st_bbs_list_defaults(first)->custom_screen_mode.columns == 92);
	CHECK(st_bbs_list_find(first, "Invalid")->profile->custom_screen_mode.columns == 0);
	CHECK(st_bbs_list_find(first, "Empty Field")->profile->custom_screen_mode.columns == 0);
	CHECK(st_bbs_list_find(first, "Out of range")->profile->custom_screen_mode.columns == 0);
	CHECK(copy_named(&local, first, "Legacy") == 0 && local.custom_screen_mode.columns == 0);
	CHECK(copy_named(&stale, second, "Legacy") == 0);
	local.custom_screen_mode = (struct st_custom_screen_mode) {80, 25, 16, 4, 3};
	CHECK(st_bbs_list_update(first, "Legacy", &local, NULL) == 0);
	strcpy(stale.comment, "concurrent edit");
	CHECK(st_bbs_list_update(second, "Legacy", &stale, NULL) == 0);
	CHECK(copy_named(&stale, second, "Legacy") == 0 && stale.custom_screen_mode.font_height == 16);
	local.custom_screen_mode.rows = 35;
	stale.custom_screen_mode.columns = 90;
	CHECK(st_bbs_list_update(first, "Legacy", &local, NULL) == 0);
	CHECK(st_bbs_list_update(second, "Legacy", &stale, NULL) == IO_ERROR_CONFLICT);
	local.custom_screen_mode = (struct st_custom_screen_mode) {0};
	CHECK(st_bbs_list_update(first, "Legacy", &local, NULL) == 0);
	CHECK(st_bbs_list_reload(second) == 0);
	CHECK(st_bbs_list_find(second, "Legacy")->profile->custom_screen_mode.columns == 0);
	CHECK(!ini_section_has_key(ini_document_find_section(second->personal_document, "Legacy"), "CustomScreenMode"));
	st_bbs_list_close(first);
	st_bbs_list_close(second);
	st_profile_dispose(&local);
	st_profile_dispose(&stale);
	return 0;
}

static int
check_graphics_transactions(const struct st_app_paths *base)
{
	const char         *path  = ST_BBS_TEST_DIRECTORY "/graphics.lst";
	struct st_app_paths paths = *base;
	paths.personal_list       = (char *)path;
	st_bbs_list_t    *first = NULL, *second = NULL;
	struct st_profile local, stale;
	st_profile_init(&local);
	st_profile_init(&stale);
	CHECK(fs_create_parent_directories(path) == 0);
	CHECK(write_text(path, "RIP=RIPv3\nRIP3HalfDuplex=true\n[Graphics]\nRIP=RIPv1\n"
		    "RIP3NonDestructiveBackspace=true\nRIP3BackspaceSendsDEL=true\nExtra=keep\n") == 0);
	CHECK(st_bbs_list_open(&first, &paths, NULL, 0) == 0);
	CHECK(st_bbs_list_open(&second, &paths, NULL, 0) == 0);
	CHECK(copy_named(&local, first, "Graphics") == 0);
	CHECK(copy_named(&stale, second, "Graphics") == 0);
	local.graphics_mode = ST_GRAPHICS_SKYPIX_31;
	CHECK(st_bbs_list_update(first, "Graphics", &local, NULL) == 0);
	CHECK(st_bbs_list_reload(first) == 0);
	CHECK(st_bbs_list_find(first, "Graphics")->profile->graphics_mode == ST_GRAPHICS_SKYPIX_31);
	CHECK(file_contains(path, "SkyPix (Kick 3.1)") && file_contains(path, "Extra=keep"));
	strcpy(stale.comment, "concurrent comment");
	CHECK(st_bbs_list_update(second, "Graphics", &stale, NULL) == 0);
	CHECK(st_bbs_list_find(second, "Graphics")->profile->graphics_mode == ST_GRAPHICS_SKYPIX_31);
	CHECK(copy_named(&local, first, "Graphics") == 0);
	CHECK(copy_named(&stale, second, "Graphics") == 0);
	local.graphics_mode = ST_GRAPHICS_SKYPIX_13;
	stale.graphics_mode = ST_GRAPHICS_NONE;
	CHECK(st_bbs_list_update(first, "Graphics", &local, NULL) == 0);
	CHECK(st_bbs_list_update(second, "Graphics", &stale, NULL) == IO_ERROR_CONFLICT);
	CHECK(st_profile_copy(&local, st_bbs_list_defaults(first)));
	local.graphics_mode = ST_GRAPHICS_SKYPIX_13;
	CHECK(st_bbs_list_set_defaults(first, &local) == 0);
	st_bbs_list_close(first);
	st_bbs_list_close(second);
	CHECK(st_bbs_list_open(&first, &paths, NULL, 0) == 0);
	CHECK(st_bbs_list_defaults(first)->graphics_mode == ST_GRAPHICS_SKYPIX_13);
	CHECK(st_bbs_list_find(first, "Graphics")->profile->graphics_mode == ST_GRAPHICS_SKYPIX_13);
	CHECK(!file_contains(path, "RIP="));
	CHECK(!file_contains(path, "RIP3HalfDuplex") && !file_contains(path, "RIP3NonDestructiveBackspace")
	      && !file_contains(path, "RIP3BackspaceSendsDEL"));
	st_bbs_list_close(first);
	st_profile_dispose(&local);
	st_profile_dispose(&stale);
	CHECK(fs_remove_file(path) == 0);
	(void)fs_remove_file(ST_BBS_TEST_DIRECTORY "/graphics.lst.lock");
	return 0;
}

static int
check_script_codec(void)
{
	static const char *const lists[]    = {"one, two ,one", "good,bad-name", "syncterm_menu", ""};
	static const char *const expected[] = {"one,two", "", "", ""};
	for (size_t i = 0; i < sizeof(lists) / sizeof(lists[0]); ++i) {
		ini_document_t   *document = NULL;
		struct st_profile profile;
		CHECK(ini_document_create(&document) == 0);
		CHECK(ini_section_set_string(ini_document_root(document), "WrenScripts", lists[i],
			  &ini_default_style)
		      == 0);
		CHECK(st_bbs_decode_profile(&profile, ini_document_root(document), "Example", false, NULL) == 0);
		CHECK(strcmp(profile.wren_scripts, expected[i]) == 0);
		st_profile_dispose(&profile);
		ini_document_free(&document);
	}
	return 0;
}

static int
check_profile_default_ports(void)
{
	static const struct {
		const char *name;
		int         type;
	} cases[] = {
	    {"Unknown",        ST_CONNECTION_UNKNOWN        },
	    {"RLogin",         ST_CONNECTION_RLOGIN         },
	    {"RLoginReversed", ST_CONNECTION_RLOGIN_REVERSED},
	    {"Telnet",         ST_CONNECTION_TELNET         },
	    {"Raw",            ST_CONNECTION_RAW            },
	    {"SSH",            ST_CONNECTION_SSH            },
	    {"SSHNA",          ST_CONNECTION_SSH_NO_AUTH    },
	    {"Modem",          ST_CONNECTION_MODEM          },
	    {"Serial",         ST_CONNECTION_SERIAL         },
	    {"NoRTS",          ST_CONNECTION_SERIAL_3WIRE   },
	    {"Shell",          ST_CONNECTION_SHELL          },
	    {"MBBSGhost",      ST_CONNECTION_MBBS_GHOST     },
	    {"TelnetS",        ST_CONNECTION_TELNET_TLS     },
	    {"MQTT",           ST_CONNECTION_MQTT           },
	    {"WSTelnet",       ST_CONNECTION_TELNET_WS      },
	    {"WSSTelnet",      ST_CONNECTION_TELNET_WSS     },
	    {"D-Modem",        ST_CONNECTION_DMODEM         },
	};

	char text[128];

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
		ini_document_t   *document = NULL;
		struct st_profile profile;
		ini_section_t    *section;
		int length = snprintf(text, sizeof(text), "[Profile]\nConnectionType=%s\n", cases[i].name);

		CHECK(length > 0 && (size_t)length < sizeof(text));
		CHECK(ini_document_parse(&document, text, (size_t)length) == 0);
		section = ini_document_find_section(document, "Profile");
		CHECK(section != NULL);
		CHECK(st_bbs_decode_profile(&profile, section, "Profile", false, NULL) == 0);
		CHECK(profile.connection_type == cases[i].type);
		CHECK(profile.address_family == ST_ADDRESS_FAMILY_UNSPECIFIED);
		CHECK(profile.port == st_connection_default_port((enum st_connection_type)cases[i].type));
		st_profile_dispose(&profile);
		ini_document_free(&document);
	}
	{
		static const char explicit_port[] = "[Profile]\nConnectionType=Raw\nPort=4567\n";
		ini_document_t   *document        = NULL;
		struct st_profile profile;
		ini_section_t    *section;

		CHECK(ini_document_parse(&document, explicit_port, sizeof(explicit_port) - 1) == 0);
		section = ini_document_find_section(document, "Profile");
		CHECK(section != NULL);
		CHECK(st_bbs_decode_profile(&profile, section, "Profile", false, NULL) == 0);
		CHECK(profile.port == 4567);
		st_profile_dispose(&profile);
		ini_document_free(&document);
	}
	return 0;
}

static int
check_profile_encodings(void)
{
	static const struct {
		const char *source;
		int         expected;
		const char *saved;
	} cases[] = {
	    {"[Entry]\nFont=Codepage 850 Multilingual Latin I\n",                   ST_CODEPAGE_CP850,         "CP850"   },
	    {"[Entry]\nConnectionType=Shell\n",                                     ST_CODEPAGE_CP437,         "CP437"   },
	    {"[Entry]\nConnectionType=Shell\nScreenMode=80x25\n"
	     "Font=Codepage 850 Multilingual Latin I\n",	       ST_CODEPAGE_CP850,         "CP850"   },
	    {"[Entry]\nConnectionType=Shell\nScreenMode=AtariST80x25\n"
	     "Font=Codepage 850 Multilingual Latin I\n",	       ST_CODEPAGE_CP850,         "CP850"   },
	    {"[Entry]\nConnectionType=Shell\nFont=Custom font\n",                   ST_CODEPAGE_CP437,         "CP437"   },
	    {"[Entry]\nConnectionType=Shell\nEncoding=UTF-8\n"
	     "Font=Codepage 850 Multilingual Latin I\n",	       ST_PROFILE_ENCODING_UTF8,  "UTF-8"   },
	    {"[Entry]\nConnectionType=Shell\nEncoding=CP1251\n",                    ST_CODEPAGE_CP1251,        "CP1251"  },
	    {"[Entry]\nConnectionType=Shell\nScreenMode=C128-40col\n"
	     "Font=Commodore 128 (Lower)\n",			   ST_CODEPAGE_PETSCII_LOWER, "PETSCIIL"},
	    {"[Entry]\nConnectionType=Shell\nScreenMode=C64\n"
	     "Font=Commodore 64 (UPPER)\n",			    ST_CODEPAGE_PETSCII_UPPER, "PETSCIIU"},
	    {"[Entry]\nConnectionType=Shell\nScreenMode=C64\n"
	     "Font=Commodore 64 (Lower)\n",			    ST_CODEPAGE_PETSCII_LOWER, "PETSCIIL"},
	    {"[Entry]\nConnectionType=Shell\nScreenMode=C128-40col\n"
	     "Font=Commodore 128 (UPPER)\n",			   ST_CODEPAGE_PETSCII_UPPER, "PETSCIIU"},
	    {"[Entry]\nConnectionType=Shell\nScreenMode=C128-80col\n"
	     "Font=Commodore 128 (Lower)\n",			   ST_CODEPAGE_PETSCII_LOWER, "PETSCIIL"},
	    {"[Entry]\nConnectionType=Shell\nScreenMode=Atari\nFont=Atari\n",       ST_CODEPAGE_ATASCII,       "ATASCII" },
	    {"[Entry]\nConnectionType=Shell\nScreenMode=Atari-XEP80\nFont=Atari\n", ST_CODEPAGE_ATASCII,
	     "ATASCII"                                                                                                   },
	    {"[Entry]\nConnectionType=Shell\nScreenMode=Prestel\nFont=Prestel\n",   ST_CODEPAGE_PRESTEL,       "PRESTEL" },
	    {"[Entry]\nConnectionType=Shell\nScreenMode=BBCMicro7\nFont=Prestel\n", ST_CODEPAGE_PRESTEL,
	     "PRESTEL"                                                                                                   },
	    {"[Entry]\nConnectionType=Shell\nScreenMode=AtariST80x25\n",            ST_CODEPAGE_CP437,         "CP437"   },
	    {"[Entry]\nEncoding=CP850B\n",                                          ST_CODEPAGE_CP850,         "CP850"   },
	    {"[Entry]\nEncoding=PRESTEL-SEP\n",                                     ST_CODEPAGE_PRESTEL,       "PRESTEL" },
	    {"[Entry]\nScreenMode=VIC-20\nFont=VIC-20 (UPPER)\n", ST_CODEPAGE_PETSCII_UPPER, "PETSCIIU"},
	    {"[Entry]\nScreenMode=VIC-20\nFont=VIC-20 (Lower)\n", ST_CODEPAGE_PETSCII_LOWER, "PETSCIIL"},
	    {"[Entry]\nScreenMode=ProTERM-IIc\nFont=Apple IIc\n", ST_CODEPAGE_APPLE_IIC, "APPLE-IIC"},
	    {"[Entry]\nScreenMode=ProTERM-IIgs\nFont=Apple IIgs\nEncoding=CP437\n", ST_CODEPAGE_APPLE_IIGS, "APPLE-IIGS"},
	    {"[Entry]\nScreenMode=ProTERM-IIc\nFont=Apple IIc\nGraphics=SkyPix (Kick 3.1)\nEncoding=UTF-8\n", ST_PROFILE_ENCODING_UTF8, "UTF-8"},
	    {"[Entry]\nEncoding=invalid\n",                                         ST_CODEPAGE_CP437,         "CP437"   },
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
		ini_document_t   *document = NULL;
		ini_section_t    *section;
		struct st_profile profile;

		CHECK(ini_document_parse(&document, cases[i].source, strlen(cases[i].source)) == 0);
		section = ini_document_find_section(document, "Entry");
		CHECK(section != NULL);
		CHECK(st_bbs_decode_profile(&profile, section, "Entry", false, NULL) == 0);
		CHECK(strcmp(profile.font, ini_section_get_string(section, "Font", "Codepage 437 English")) == 0);
		CHECK(profile.encoding == cases[i].expected);
		CHECK(st_bbs_encode_profile(section, &profile, false) == 0);
		CHECK(strcmp(ini_section_find(section, "Font"), profile.font) == 0);
		CHECK(strcmp(ini_section_find(section, "Encoding"), cases[i].saved) == 0);
		st_profile_dispose(&profile);
		ini_document_free(&document);
	}
	return 0;
}

static int
check_scripts_are_per_entry(const struct st_app_paths *base)
{
	struct st_app_paths        paths = *base;
	st_bbs_list_t             *list  = NULL;
	struct st_profile          profile;
	const struct st_bbs_entry *entry;

	paths.personal_list = ST_BBS_TEST_DIRECTORY "/scripts-defaults.lst";
	CHECK(write_text(paths.personal_list,
		  "WrenScripts=root_script\n"
		  "[Empty]\nAddress=empty.example\n"
		  "[Explicit]\nAddress=explicit.example\nWrenScripts=entry_script\n")
	      == 0);
	CHECK(st_bbs_list_open(&list, &paths, NULL, 0) == 0);
	CHECK(st_bbs_list_defaults(list)->wren_scripts[0] == '\0');
	entry = st_bbs_list_find(list, "Empty");
	CHECK(entry != NULL && entry->profile->wren_scripts[0] == '\0');
	entry = st_bbs_list_find(list, "Explicit");
	CHECK(entry != NULL && strcmp(entry->profile->wren_scripts, "entry_script") == 0);

	st_profile_init(&profile);
	CHECK(st_profile_copy(&profile, st_bbs_list_defaults(list)));
	strcpy(profile.name, "New");
	CHECK(st_bbs_list_add(list, &profile, NULL) == 0);
	CHECK(st_bbs_list_find(list, "New")->profile->wren_scripts[0] == '\0');
	CHECK(copy_named(&profile, list, "Empty") == 0);
	strcpy(profile.comment, "edited without adding scripts");
	CHECK(st_bbs_list_update(list, "Empty", &profile, NULL) == 0);
	CHECK(st_profile_copy(&profile, st_bbs_list_defaults(list)));
	profile.hide_status = true;
	CHECK(st_bbs_list_set_defaults(list, &profile) == 0);
	CHECK(st_bbs_list_reload(list) == 0);
	CHECK(st_bbs_list_defaults(list)->wren_scripts[0] == '\0');
	CHECK(st_bbs_list_find(list, "Empty")->profile->wren_scripts[0] == '\0');
	CHECK(st_bbs_list_find(list, "New")->profile->wren_scripts[0] == '\0');
	CHECK(strcmp(st_bbs_list_find(list, "Explicit")->profile->wren_scripts, "entry_script") == 0);
	st_profile_dispose(&profile);
	st_bbs_list_close(list);
	return 0;
}

static int
check_dmodem_overrides(const struct st_app_paths *base)
{
	struct st_app_paths paths = *base;
	st_bbs_list_t *list = NULL;
	struct st_profile profile;

	paths.personal_list = ST_BBS_TEST_DIRECTORY "/dmodem.lst";
	CHECK(write_text(paths.personal_list,
		  "DModemInit=ATZ\nVoipMsRoute=Premium\n"
		  "[Board]\nConnectionType=D-Modem\nAddress=14165550123\n"
		  "[Other]\nConnectionType=D-Modem\nAddress=14165550124\nVoipMsRoute=4294967298\n") == 0);
	CHECK(st_bbs_list_open(&list, &paths, NULL, 0) == 0);
	CHECK(!*st_bbs_list_defaults(list)->dmodem_init);
	CHECK(st_bbs_list_defaults(list)->voipms_route == ST_VOIPMS_ROUTE_DEFAULT);
	st_profile_init(&profile);
	CHECK(copy_named(&profile, list, "Board") == 0);
	strcpy(profile.dmodem_init, "ATX3+MS=CLEAR");
	profile.voipms_route = ST_VOIPMS_ROUTE_VALUE;
	CHECK(st_bbs_list_update(list, "Board", &profile, NULL) == 0);
	CHECK(st_bbs_list_reload(list) == 0);
	CHECK(copy_named(&profile, list, "Other") == 0);
	CHECK(!*profile.dmodem_init && profile.voipms_route == ST_VOIPMS_ROUTE_DEFAULT);
	CHECK(copy_named(&profile, list, "Board") == 0);
	CHECK(!strcmp(profile.dmodem_init, "ATX3+MS=CLEAR") && profile.voipms_route == ST_VOIPMS_ROUTE_VALUE);
	profile.dmodem_init[0] = '\0';
	profile.voipms_route = ST_VOIPMS_ROUTE_DEFAULT;
	CHECK(st_bbs_list_update(list, "Board", &profile, NULL) == 0);
	CHECK(st_bbs_list_reload(list) == 0);
	CHECK(copy_named(&profile, list, "Board") == 0);
	CHECK(!*profile.dmodem_init && profile.voipms_route == ST_VOIPMS_ROUTE_DEFAULT);
	st_profile_dispose(&profile);
	st_bbs_list_close(list);
	return 0;
}

static int
check_connection_stats(const struct st_app_paths *base)
{
	struct st_app_paths paths = *base;
	st_bbs_list_t      *first = NULL, *second = NULL;
	struct st_profile   profile, other;
	uint32_t            calls = 0;
	paths.personal_list       = ST_BBS_TEST_DIRECTORY "/stats.lst";
	CHECK(write_text(paths.personal_list,
		  "BeDumb=true\nTelnetLogLevel=Debug\n"
		  "[Counter]\nTotalCalls=7\nComment=original\nUnknown=retain\n"
		  "BeDumb=true\nTelnetLogLevel=Debug\n")
	      == 0);
	CHECK(st_bbs_list_open(&first, &paths, NULL, 0) == 0);
	CHECK(st_bbs_list_open(&second, &paths, NULL, 0) == 0);
	st_profile_init(&profile);
	st_profile_init(&other);
	CHECK(copy_named(&profile, first, "Counter") == 0);
	CHECK(copy_named(&other, second, "Counter") == 0);
	strcpy(other.comment, "concurrent");
	CHECK(st_bbs_list_update(second, other.name, &other, NULL) == 0);
	CHECK(file_contains(paths.personal_list, "BeDumb"));
	/* The root is not the affected section until defaults are saved. */
	CHECK(st_profile_copy(&other, st_bbs_list_defaults(second)));
	other.hide_status = true;
	CHECK(st_bbs_list_set_defaults(second, &other) == 0);
	CHECK(!file_contains(paths.personal_list, "TelnetLogLevel"));
	CHECK(!file_contains(paths.personal_list, "BeDumb"));
	CHECK(st_bbs_list_record_connection(first, &profile, 1700000000, &calls) == 0);
	CHECK(calls == 8);
	CHECK(st_bbs_list_record_connection(second, &profile, 1700000001, &calls) == 0);
	CHECK(calls == 9);
	CHECK(strcmp(st_bbs_list_find(second, "Counter")->profile->comment, "concurrent") == 0);
	CHECK(st_bbs_list_find(second, "Counter")->profile->connected == 1700000001);
	CHECK(file_contains(paths.personal_list, "Unknown=retain"));
	/* System entries become personal without modifying their source. */
	strcpy(profile.name, "Promoted");
	profile.source = ST_PROFILE_SOURCE_SYSTEM;
	profile.calls  = 99;
	CHECK(st_bbs_list_record_connection(first, &profile, 1700000002, &calls) == 0 && calls == 1);
	CHECK(st_bbs_list_find(first, "Promoted")->source == ST_BBS_SOURCE_PERSONAL);
	profile.source = ST_PROFILE_SOURCE_USER;
	strcpy(profile.name, "Deleted");
	CHECK(st_bbs_list_record_connection(first, &profile, 1700000003, &calls) == IO_ERROR_NOT_FOUND);
	CHECK(calls == 1);
	st_profile_dispose(&profile);
	st_profile_dispose(&other);
	st_bbs_list_close(first);
	st_bbs_list_close(second);
	return 0;
}

static int
check_encoding_persistence(const struct st_app_paths *base_paths)
{
	char                     personal[sizeof(ST_BBS_TEST_DIRECTORY) + 32];
	struct st_app_paths      paths  = *base_paths;
	st_bbs_list_t           *first  = NULL;
	st_bbs_list_t           *second = NULL;
	struct st_profile        profile, other;
	const struct st_profile *saved;

	(void)snprintf(personal, sizeof(personal), "%s/encodings.lst", ST_BBS_TEST_DIRECTORY);
	paths.personal_list = personal;
	CHECK(write_text(personal,
		  "Encoding=CP437\n[EncodingEntry]\nConnectionType=SSH\nPort=22\n"
		  "Font=Codepage 437 English\nScreenMode=80x50\nNoStatus=true\n"
		  "[LegacyShell]\nConnectionType=Shell\nFont=Codepage 437 English\n"
		  "[LegacyApple]\nScreenMode=ProTERM-IIc\nEncoding=CP437\n")
	      == 0);
	CHECK(st_bbs_list_open(&first, &paths, NULL, 0) == 0);
	st_profile_init(&profile);
	st_profile_init(&other);
	CHECK(copy_named(&profile, first, "EncodingEntry") == 0);
	CHECK(profile.encoding == ST_CODEPAGE_CP437);
	profile.encoding = ST_PROFILE_ENCODING_UTF8;
	CHECK(st_bbs_list_update(first, "EncodingEntry", &profile, NULL) == 0);
	CHECK(st_bbs_list_reload(first) == 0);
	CHECK(st_bbs_list_find(first, "EncodingEntry")->profile->encoding == ST_PROFILE_ENCODING_UTF8);
	CHECK(strcmp(ini_section_find(ini_document_find_section(first->personal_document, "EncodingEntry"),
			 "Encoding"),
		  "UTF-8")
	      == 0);

	/* A transport-only edit must retain the independently saved display. */
	profile.connection_type = ST_CONNECTION_TELNET;
	profile.port            = 23;
	CHECK(st_bbs_list_update(first, "EncodingEntry", &profile, NULL) == 0);
	st_bbs_list_close(first);
	CHECK(st_bbs_list_open(&first, &paths, NULL, 0) == 0);
	saved = st_bbs_list_find(first, "EncodingEntry")->profile;
	CHECK(saved->connection_type == ST_CONNECTION_TELNET && saved->port == 23);
	CHECK(saved->encoding == ST_PROFILE_ENCODING_UTF8);
	CHECK(strcmp(saved->font, "Codepage 437 English") == 0);
	CHECK(saved->screen_mode == ST_SCREEN_MODE_80X50 && saved->hide_status);
	profile.screen_mode = ST_SCREEN_MODE_AMIGA_640X400;
	CHECK(st_bbs_list_update(first, "EncodingEntry", &profile, NULL) == 0);
	CHECK(st_bbs_list_reload(first) == 0);
	CHECK(st_bbs_list_find(first, "EncodingEntry")->profile->screen_mode == ST_SCREEN_MODE_AMIGA_640X400);
	CHECK(strcmp(ini_section_find(ini_document_find_section(first->personal_document, "EncodingEntry"),
			 "ScreenMode"),
		  "Amiga640x400")
	      == 0);
	profile.screen_mode = ST_SCREEN_MODE_CGA_80X25;
	CHECK(st_bbs_list_update(first, "EncodingEntry", &profile, NULL) == 0);
	CHECK(st_bbs_list_reload(first) == 0);
	CHECK(st_bbs_list_find(first, "EncodingEntry")->profile->screen_mode == ST_SCREEN_MODE_CGA_80X25);
	CHECK(strcmp(ini_section_find(ini_document_find_section(first->personal_document, "EncodingEntry"),
			 "ScreenMode"),
		  "CGA80x25")
	      == 0);

	/* A stale writer changing another field preserves the remote encoding. */
	CHECK(st_bbs_list_open(&second, &paths, NULL, 0) == 0);
	CHECK(copy_named(&profile, first, "EncodingEntry") == 0);
	CHECK(copy_named(&other, second, "EncodingEntry") == 0);
	profile.encoding = ST_CODEPAGE_CP850;
	CHECK(st_bbs_list_update(first, "EncodingEntry", &profile, NULL) == 0);
	(void)strcpy(other.comment, "concurrent comment");
	CHECK(st_bbs_list_update(second, "EncodingEntry", &other, NULL) == 0);
	CHECK(st_bbs_list_reload(first) == 0);
	saved = st_bbs_list_find(first, "EncodingEntry")->profile;
	CHECK(saved->encoding == ST_CODEPAGE_CP850);
	CHECK(strcmp(saved->comment, "concurrent comment") == 0);

	/* Competing encoding edits use the same conflict rules as other fields. */
	CHECK(copy_named(&profile, first, "EncodingEntry") == 0);
	CHECK(copy_named(&other, second, "EncodingEntry") == 0);
	profile.encoding = ST_CODEPAGE_CP1251;
	other.encoding   = ST_CODEPAGE_CP865;
	CHECK(st_bbs_list_update(first, "EncodingEntry", &profile, NULL) == 0);
	CHECK(st_bbs_list_update(second, "EncodingEntry", &other, NULL) == IO_ERROR_CONFLICT);
	CHECK(st_bbs_list_reload(second) == 0);
	CHECK(st_bbs_list_find(second, "EncodingEntry")->profile->encoding == ST_CODEPAGE_CP1251);

	/* Defaults use the same merge path, including encoding conflicts. */
	CHECK(st_profile_copy(&profile, st_bbs_list_defaults(first)));
	profile.encoding = ST_PROFILE_ENCODING_UTF8;
	CHECK(st_bbs_list_set_defaults(first, &profile) == 0);
	CHECK(st_bbs_list_reload(first) == 0);
	CHECK(st_bbs_list_defaults(first)->encoding == ST_PROFILE_ENCODING_UTF8);
	CHECK(strcmp(ini_section_find(ini_document_root(first->personal_document), "Encoding"), "UTF-8") == 0);
	CHECK(st_bbs_list_reload(second) == 0);
	CHECK(st_profile_copy(&profile, st_bbs_list_defaults(first)));
	CHECK(st_profile_copy(&other, st_bbs_list_defaults(second)));
	profile.encoding = ST_CODEPAGE_CP850;
	CHECK(st_bbs_list_set_defaults(first, &profile) == 0);
	(void)strcpy(other.terminal_name, "concurrent-defaults");
	CHECK(st_bbs_list_set_defaults(second, &other) == 0);
	CHECK(st_bbs_list_reload(first) == 0);
	CHECK(st_bbs_list_defaults(first)->encoding == ST_CODEPAGE_CP850);
	CHECK(strcmp(st_bbs_list_defaults(first)->terminal_name, "concurrent-defaults") == 0);
	CHECK(st_profile_copy(&profile, st_bbs_list_defaults(first)));
	CHECK(st_profile_copy(&other, st_bbs_list_defaults(second)));
	profile.encoding = ST_CODEPAGE_CP1251;
	other.encoding   = ST_PROFILE_ENCODING_UTF8;
	CHECK(st_bbs_list_set_defaults(first, &profile) == 0);
	CHECK(st_bbs_list_set_defaults(second, &other) == IO_ERROR_CONFLICT);
	CHECK(st_bbs_list_reload(second) == 0);
	CHECK(st_bbs_list_defaults(second)->encoding == ST_CODEPAGE_CP1251);
	CHECK(st_bbs_list_find(second, "EncodingEntry")->profile->encoding == ST_CODEPAGE_CP1251);

	CHECK(copy_named(&profile, first, "LegacyApple") == 0);
	CHECK(profile.encoding == ST_CODEPAGE_APPLE_IIC);
	profile.hide_status = false;
	CHECK(st_bbs_list_update(first, "LegacyApple", &profile, NULL) == 0);
	CHECK(strcmp(ini_section_find(ini_document_find_section(first->personal_document, "LegacyApple"), "Encoding"),
	    "APPLE-IIC") == 0);
	/* A transport edit preserves the font-derived encoding and makes it
	 * explicit on disk even when encoding itself was not edited. */
	CHECK(copy_named(&profile, first, "LegacyShell") == 0);
	CHECK(profile.encoding == ST_CODEPAGE_CP437);
	profile.connection_type = ST_CONNECTION_TELNET;
	profile.port            = 23;
	CHECK(st_bbs_list_update(first, "LegacyShell", &profile, NULL) == 0);
	CHECK(st_bbs_list_reload(first) == 0);
	CHECK(st_bbs_list_find(first, "LegacyShell")->profile->encoding == ST_CODEPAGE_CP437);
	CHECK(strcmp(ini_section_find(ini_document_find_section(first->personal_document, "LegacyShell"),
			 "Encoding"),
		  "CP437")
	      == 0);
	st_profile_dispose(&profile);
	st_profile_dispose(&other);
	st_bbs_list_close(first);
	st_bbs_list_close(second);
	return 0;
}

static int
check_v19_list(const struct st_app_paths *original)
{
	/* v1.9 add_bbs() used padded keys, xpdev C literals and a signed short port. */
	static const char text[] =
	    "\tUserName       =default user\r\n"
	    "\r\n[The [Board]]\r\n"
	    "\tAddress        =board.example\r\n"
	    "\tPort           =-25536\r\n"
	    "\tAdded          =Jan  2 2020 03:04:05\r\n"
	    "\tLastConnected  =Never\r\n"
	    "\tTotalCalls     =42\r\n"
	    "\tUserName       :\" O\\'Brien\"\r\n"
	    "\tPassword       :\" p\\'ass\\\\word \"\r\n"
	    "\tSystemPassword :\"\\e\\a\\b\\x01\"\r\n"
	    "\tConnectionType =Telnet\r\n"
	    "\tRIP            =RIPv1\r\n"
	    "\tTelnetLogLevel =Debug\r\n"
	    "\tComment        =original\r\n"
	    "\r\n[Other]\r\n"
	    "\tAddress        =other.example\r\n"
	    "\tPassword       =a:b=c;d\\e\r\n"
	    "\tPort           =-32769\r\n";
	char                personal[sizeof(ST_BBS_TEST_DIRECTORY) + 32];
	char                lock_path[sizeof(personal) + 8];
	struct st_app_paths paths = *original;
	st_bbs_list_t      *list  = NULL;
	struct st_profile   profile;

	(void)snprintf(personal, sizeof(personal), "%s/v19.lst", ST_BBS_TEST_DIRECTORY);
	paths.personal_list = personal;
	paths.shared_list   = NULL;
	CHECK(write_text(personal, text) == 0);
	CHECK(st_bbs_list_open(&list, &paths, NULL, 0) == 0);
	CHECK(file_contains(personal, text));
	st_profile_init(&profile);
	for (int pass = 0; pass < 2; ++pass) {
		CHECK(st_bbs_list_count(list) == 2);
		CHECK(!strcmp(st_bbs_list_defaults(list)->username, "default user"));
		CHECK(copy_named(&profile, list, "The [Board]") == 0);
		CHECK(!strcmp(profile.username, " O'Brien"));
		CHECK(!strcmp(profile.password, " p'ass\\word "));
		CHECK(!strcmp(profile.system_password, "\x1b\a\b\x01"));
		CHECK(profile.port == 40000 && profile.connection_type == ST_CONNECTION_TELNET);
		CHECK(profile.added != 0 && profile.connected == 0 && profile.calls == 42);
		CHECK(profile.protocol_log_level == ST_PROFILE_LOG_DEBUG);
		CHECK(profile.graphics_mode == ST_GRAPHICS_RIP_1);
		CHECK(!strcmp(profile.comment, pass ? "edited" : "original"));
		const struct st_bbs_entry *other = st_bbs_list_find(list, "Other");
		CHECK(other && !strcmp(other->profile->password, "a:b=c;d\\e"));
		CHECK(other->profile->port == 22);
		if (pass == 0) {
			strcpy(profile.comment, "edited");
			CHECK(st_bbs_list_update(list, profile.name, &profile, NULL) == 0);
			CHECK(st_bbs_list_reload(list) == 0);
		}
	}
	CHECK(file_contains(personal, "\tPassword       :\" p\\'ass\\\\word \"\r\n"));
	st_profile_dispose(&profile);
	st_bbs_list_close(list);
	CHECK(fs_remove_file(personal) == 0);
	(void)snprintf(lock_path, sizeof(lock_path), "%s.lock", personal);
	CHECK(fs_remove_file(lock_path) == 0);
	return 0;
}

static int
check_loaded_names(const struct st_app_paths *original)
{
	static const char full[]      = "A Brother To Dragons (Photon BBS)";
	static const char truncated[] = "A Brother To Dragons (Photon B";
	static const char text[] =
	    "[A Brother To Dragons (Photon BBS)]\nAddress=first.example\nPassword=keep-first\n"
	    "[A Brother To Dragons (Photon BBS) again]\nAddress=last.example\n"
	    "Unknown=preserve\n[[Short name]]\nAddress=short.example\n";
	char                personal[sizeof(ST_BBS_TEST_DIRECTORY) + 32];
	char                lock_path[sizeof(personal) + 8];
	char                missing[sizeof(personal)];
	char                prefix[ST_PROFILE_NAME_MAX + 1];
	char                unicode[128];
	struct st_app_paths paths = *original;
	st_bbs_list_t      *list  = NULL;
	struct st_profile   profile;

	/* Two- and four-byte scalars hit the scalar and byte limits separately. */
	for (size_t i = 0; i < 31; ++i)
		memcpy(unicode + i * 2, "\xc3\x85", 2);
	unicode[62] = '\0';
	CHECK(st_bbs_loaded_name(prefix, unicode));
	CHECK(strlen(prefix) == 60 && memcmp(prefix, unicode, 60) == 0);
	for (size_t i = 0; i < 16; ++i)
		memcpy(unicode + i * 4, "\xf0\x9f\x98\x80", 4);
	unicode[64] = '\0';
	CHECK(st_bbs_loaded_name(prefix, unicode));
	CHECK(strlen(prefix) == 60 && memcmp(prefix, unicode, 60) == 0);
	/* A byte limit inside a scalar, and a scalar limit on trailing space. */
	for (size_t i = 0; i < 14; ++i)
		memcpy(unicode + i * 4, "\xf0\x9f\x98\x80", 4);
	strcpy(unicode + 56, "AB\xf0\x9f\x98\x80");
	CHECK(st_bbs_loaded_name(prefix, unicode));
	CHECK(strlen(prefix) == 58 && memcmp(prefix, unicode, 58) == 0);
	memset(unicode, 'A', 29);
	strcpy(unicode + 29, " B");
	CHECK(st_bbs_loaded_name(prefix, unicode));
	CHECK(strlen(prefix) == 29);
	CHECK(!st_bbs_loaded_name(prefix, "invalid\x01 name"));
	CHECK(st_bbs_loaded_name(prefix, "[Short name]"));
	CHECK(strcmp(prefix, "[Short name]") == 0);

	CHECK(snprintf(personal, sizeof(personal), "%s/long-names.lst", ST_BBS_TEST_DIRECTORY)
	      < (int)sizeof(personal));
	paths.personal_list = personal;
	paths.shared_list   = NULL;
	CHECK(snprintf(missing, sizeof(missing), "%s/long-missing.lst", ST_BBS_TEST_DIRECTORY)
	      < (int)sizeof(missing));
	paths.cached_system_list = missing;
	CHECK(write_text(personal, text) == 0);
	CHECK(st_bbs_list_open(&list, &paths, NULL, 0) == 0);
	CHECK(st_bbs_list_count(list) == 2);
	CHECK(st_bbs_list_diagnostic_count(list) == 3);
	CHECK(st_bbs_list_diagnostic_at(list, 2)->status == IO_ERROR_ALREADY_EXISTS);
	const struct st_bbs_diagnostic *diagnostic = st_bbs_list_diagnostic_at(list, 0);
	CHECK(diagnostic->status == IO_ERROR_NAME_TOO_LONG);
	CHECK(strcmp(diagnostic->section_name, full) == 0);
	st_profile_init(&profile);
	CHECK(copy_named(&profile, list, "[SHORT NAME]") == 0);
	CHECK(strcmp(profile.name, "[Short name]") == 0);
	CHECK(strcmp(profile.address, "short.example") == 0);
	CHECK(copy_named(&profile, list, truncated) == 0);
	CHECK(strcmp(profile.address, "last.example") == 0);
	strcpy(profile.address, "edited.example");
	CHECK(st_bbs_list_update(list, truncated, &profile, NULL) == 0);
	CHECK(st_bbs_list_reload(list) == 0);
	CHECK(strcmp(st_bbs_list_find(list, truncated)->profile->address, "edited.example") == 0);
	CHECK(ini_document_section_count(list->personal_document) == 3);
	CHECK(file_contains(personal, "Password=keep-first"));
	CHECK(file_contains(personal, "Unknown=preserve"));
	/* Renaming or deleting the visible section reveals the earlier one. */
	strcpy(profile.name, "Renamed [entry");
	CHECK(st_bbs_list_update(list, truncated, &profile, NULL) == 0);
	CHECK(st_bbs_list_reload(list) == 0);
	CHECK(!strcmp(st_bbs_list_find(list, truncated)->profile->password, "keep-first"));
	CHECK(st_bbs_list_find(list, profile.name) != NULL);
	CHECK(st_bbs_list_remove(list, profile.name, NULL) == 0);
	CHECK(st_bbs_list_count(list) == 2);
	strcpy(profile.name, "Closing ]");
	CHECK(st_bbs_list_add(list, &profile, NULL) == 0);
	CHECK(file_contains(personal, "[Closing ]]"));
	CHECK(st_bbs_list_reload(list) == 0);
	CHECK(copy_named(&profile, list, "Closing ]") == 0);
	CHECK(strcmp(profile.address, "edited.example") == 0);
	st_profile_dispose(&profile);
	CHECK(write_text(personal, text) == 0);
	CHECK(st_bbs_list_reload(list) == 0);
	CHECK(st_bbs_list_remove(list, truncated, NULL) == 0);
	CHECK(st_bbs_list_reload(list) == 0);
	CHECK(st_bbs_list_count(list) == 2);
	CHECK(!strcmp(st_bbs_list_find(list, truncated)->profile->password, "keep-first"));
	CHECK(st_bbs_list_remove(list, truncated, NULL) == 0);
	CHECK(st_bbs_list_count(list) == 1);
	CHECK(!file_contains(personal, full));
	st_bbs_list_close(list);
	CHECK(fs_remove_file(personal) == 0);
	CHECK(snprintf(lock_path, sizeof(lock_path), "%s.lock", personal) < (int)sizeof(lock_path));
	CHECK(fs_remove_file(lock_path) == 0);
	return 0;
}

static int
check_prepared_sort(void)
{
	static const char *const names[] = {"Zulu", "Alpha", "\xc3\x81lpha", "Beta", "Stra\xc3\x9f\x65", "Delta"};
	static const int         by_name[]     = {ST_BBS_SORT_NAME, ST_BBS_SORT_NAME};
	static const int         by_calls[]    = {ST_BBS_SORT_CALLS, ST_BBS_SORT_ADDRESS, ST_BBS_SORT_NAME};
	static const int         by_source[]   = {-ST_BBS_SORT_SOURCE};
	static const int         by_encoding[] = {ST_BBS_SORT_ENCODING};
	static const int         by_encoding_descending[] = {-ST_BBS_SORT_ENCODING};

	static const struct {
		const int *fields;
		size_t     count;
	} orders[] = {
	    {NULL,                   0},
            {by_name,                2},
            {by_calls,               3},
            {by_source,              1},
            {by_encoding,            1},
            {by_encoding_descending, 1}
        };
	struct st_profile         profiles[sizeof(names) / sizeof(names[0])];
	struct st_bbs_sort_record records[sizeof(profiles) / sizeof(profiles[0])];

	for (size_t i = 0; i < sizeof(profiles) / sizeof(profiles[0]); ++i) {
		st_profile_init(&profiles[i]);
		(void)strcpy(profiles[i].name, names[i]);
		(void)strcpy(profiles[i].address, i % 2 == 0 ? "omega" : "alpha");
		profiles[i].calls    = (uint32_t)(i % 3);
		profiles[i].encoding = i % 3 == 0   ? ST_PROFILE_ENCODING_UTF8
		                       : i % 3 == 1 ? ST_CODEPAGE_CP850
		                                    : ST_CODEPAGE_CP437;
	}
	for (size_t order = 0; order < sizeof(orders) / sizeof(orders[0]); ++order) {
		for (size_t i = 0; i < sizeof(records) / sizeof(records[0]); ++i) {
			records[i].profile = &profiles[i];
			records[i].source  = i % 2 == 0 ? ST_BBS_SOURCE_PERSONAL : ST_BBS_SOURCE_SHARED;
			records[i].value   = &profiles[i];
		}
		CHECK(st_bbs_sort_records(records, sizeof(records) / sizeof(records[0]), orders[order].fields,
			  orders[order].count)
		      == 0);
		for (size_t i = 0; i < sizeof(records) / sizeof(records[0]); ++i) {
			CHECK(records[i].value == records[i].profile);
			if (i != 0) {
				CHECK(st_bbs_compare_profiles(records[i - 1].profile, records[i - 1].source,
					  records[i].profile, records[i].source, orders[order].fields,
					  orders[order].count)
				      <= 0);
				if (orders[order].fields == by_encoding)
					CHECK(records[i - 1].profile->encoding <= records[i].profile->encoding);
				if (orders[order].fields == by_encoding_descending)
					CHECK(records[i - 1].profile->encoding >= records[i].profile->encoding);
			}
		}
	}
	for (size_t i = 0; i < sizeof(profiles) / sizeof(profiles[0]); ++i)
		st_profile_dispose(&profiles[i]);
	return 0;
}

int
main(void)
{
	/* bsearch() requires a non-NULL base even for an empty list. Keep a
	 * direct empty-view lookup in the UBSan test path. */
	const st_bbs_list_t empty = {0};
	CHECK(st_bbs_list_find(&empty, "missing") == NULL);
	static const char personal_text[] =
	    "; personal comment\n[Alpha]\nAddress=old.example\nUnknown=keep\n"
	    "[Alpha]\nAddress=personal.example\n"
	    "[Stra\xc3\x9f"
	    "e]\nAddress=unicode-personal.example\n";
	static const char shared_text[] =
	    "[Alpha]\nAddress=shared.example\n[Shared]\n"
	    "Address=shared-only.example\nUserName=ignored\nPassword=ignored\n"
	    "DModemInit=ATZ\nVoipMsRoute=Value\nTotalCalls=99\n[STRASSE]\nAddress=unicode-shared.example\n";
	static const char             password[] = "list password";
	struct st_app_paths           paths      = {0};
	struct st_profile             profile;
	struct st_profile             other;
	struct st_bbs_mutation_result mutation;
	struct st_list_crypto_options crypto = ST_LIST_CRYPTO_OPTIONS_AES256;
	st_bbs_list_t                *first  = NULL;
	st_bbs_list_t                *second = NULL;
	st_bbs_list_t                *verify = NULL;
	char                          personal[sizeof(ST_BBS_TEST_DIRECTORY) + 32];
	char                          shared[sizeof(ST_BBS_TEST_DIRECTORY) + 32];
	char                          cache[sizeof(ST_BBS_TEST_DIRECTORY) + 32];
	char                          system_cache[sizeof(ST_BBS_TEST_DIRECTORY) + 64];
	char                          system_list[sizeof(ST_BBS_TEST_DIRECTORY) + 96];
	char                          lock_path[sizeof(personal) + 8];
	char                          cache_item[sizeof(cache) + 128];
	char                         *public_cache_path = NULL;
	uint8_t                       picker_key[32];
	uint8_t                       reopened_picker_key[32];
	bool                          picker_key_available;
	struct fs_info                info;
	const struct st_bbs_entry    *entry;
	int                           status;

	CHECK(check_profile_default_ports() == 0);
	CHECK(check_script_codec() == 0);
	CHECK(check_graphics_codec() == 0);
	CHECK(check_complete_profile_roundtrip() == 0);
	CHECK(check_profile_encodings() == 0);
	CHECK(check_prepared_sort() == 0);
	CHECK(
	    st_bbs_name_equal("Stra\xc3\x9f"
			      "e",
		"STRASSE"));
	CHECK(st_bbs_name_equal("\xc3\x85", "A\xcc\x8a"));
	CHECK(st_bbs_name_valid("M\xc3\xbcnchen"));
	{
		ini_document_t   *document = NULL;
		struct st_profile shortened;
		CHECK(ini_document_parse(&document, "Address=long.example\n", 21) == 0);
		CHECK(st_bbs_decode_profile(&shortened, ini_document_root(document),
			  "A Brother To Dragons (Photon BBS)", false, NULL)
		      == 0);
		CHECK(strcmp(shortened.name, "A Brother To Dragons (Photon B") == 0);
		CHECK(strcmp(shortened.address, "long.example") == 0);
		st_profile_dispose(&shortened);
		ini_document_free(&document);
	}
	CHECK(st_bbs_name_valid_normalized("M\xc3\xbcnchen"));
	CHECK(!st_bbs_name_valid("A\xcc\x8a"));
	CHECK(!st_bbs_name_valid_normalized(" leading"));

	(void)snprintf(personal, sizeof(personal), "%s/personal.lst", ST_BBS_TEST_DIRECTORY);
	(void)snprintf(shared, sizeof(shared), "%s/shared.lst", ST_BBS_TEST_DIRECTORY);
	(void)snprintf(cache, sizeof(cache), "%s/cache", ST_BBS_TEST_DIRECTORY);
	(void)snprintf(system_cache, sizeof(system_cache), "%s/cache/system", ST_BBS_TEST_DIRECTORY);
	(void)snprintf(system_list, sizeof(system_list), "%s/System List.lst", system_cache);
	CHECK(fs_create_directories(system_cache) == 0);
	CHECK(write_text(personal, personal_text) == 0);
	CHECK(write_text(shared, shared_text) == 0);
	paths.settings_file          = personal;
	paths.personal_list          = personal;
	paths.shared_list            = shared;
	paths.cache_directory        = cache;
	paths.system_cache_directory = system_cache;
	paths.cached_system_list     = system_list;
	paths.download_directory     = ST_BBS_TEST_DIRECTORY;
	CHECK(check_v19_list(&paths) == 0);
	CHECK(check_loaded_names(&paths) == 0);
	CHECK(check_encoding_persistence(&paths) == 0);
	CHECK(check_graphics_transactions(&paths) == 0);
	CHECK(check_custom_modes(&paths) == 0);
	CHECK(check_connection_stats(&paths) == 0);
	CHECK(check_scripts_are_per_entry(&paths) == 0);
	CHECK(check_dmodem_overrides(&paths) == 0);

	status = st_bbs_list_open(&first, &paths, NULL, 0);
	CHECK(status == 0);
	CHECK(st_bbs_list_picker_key(first, picker_key, &picker_key_available) == 0);
	CHECK(!picker_key_available);
	CHECK(st_bbs_list_cache_path(&public_cache_path, first, "Beta") == 0);
	CHECK(path_append_separator(cache_item, sizeof(cache_item), cache) > 0);
	size_t prefix_size = strlen(cache_item);
	(void)snprintf(cache_item + prefix_size, sizeof(cache_item) - prefix_size,
	    "[u18-f44e64e75f3948e9f73f8dfa94721c4ce8cbb4f265c4790c702b2d41cfbf2753]");
	CHECK(strcmp(public_cache_path, cache_item) == 0);
	free(public_cache_path);
	public_cache_path = NULL;
	CHECK(st_bbs_cache_path_for_name(&public_cache_path, paths.cache_directory, "Beta") == 0);
	CHECK(strcmp(public_cache_path, cache_item) == 0);
	free(public_cache_path);
	public_cache_path = NULL;
	CHECK(st_bbs_list_count(first) == 3);
	entry = st_bbs_list_find(first, "alpha");
	CHECK(entry != NULL && entry->source == ST_BBS_SOURCE_PERSONAL);
	CHECK(entry->name_key_size == 5 && memcmp(entry->name_key, "alpha", entry->name_key_size) == 0);
	CHECK(entry->name_key
	      != ini_section_name_key(ini_document_find_section(first->personal_document, "Alpha"), NULL));
	CHECK(strcmp(entry->profile->address, "personal.example") == 0);
	CHECK(st_bbs_entry_shadowed(entry) != NULL);
	CHECK(st_bbs_entry_shadowed(entry)->source == ST_BBS_SOURCE_SHARED);
	CHECK(strcmp(st_bbs_entry_shadowed(entry)->profile->address, "shared.example") == 0);
	CHECK(st_bbs_list_find(first, "Shared") != NULL);
	CHECK(st_bbs_list_find(first, "Shared")->profile->username[0] == '\0');
	CHECK(st_bbs_list_find(first, "Shared")->profile->password[0] == '\0');
	CHECK(st_bbs_list_find(first, "Shared")->profile->calls == 0);
	CHECK(!*st_bbs_list_find(first, "Shared")->profile->dmodem_init);
	CHECK(st_bbs_list_find(first, "Shared")->profile->voipms_route == ST_VOIPMS_ROUTE_DEFAULT);
	entry = st_bbs_list_find(first, "strasse");
	CHECK(entry != NULL && entry->source == ST_BBS_SOURCE_PERSONAL);
	CHECK(entry->name_key_size == 7 && memcmp(entry->name_key, "strasse", entry->name_key_size) == 0);
	CHECK(st_bbs_entry_shadowed(entry) != NULL);
	CHECK(strcmp(st_bbs_entry_shadowed(entry)->profile->address, "unicode-shared.example") == 0);
	CHECK(st_bbs_sort_field_normalize(30) == ST_BBS_SORT_EXPLICIT);
	CHECK(st_bbs_sort_field_normalize(ST_BBS_SORT_LF_EXPAND) == ST_BBS_SORT_LF_EXPAND);
	CHECK(st_bbs_sort_field_normalize(ST_BBS_SORT_ENCODING) == ST_BBS_SORT_ENCODING);
	CHECK(st_bbs_sort_field_normalize(-ST_BBS_SORT_ENCODING) == -ST_BBS_SORT_ENCODING);
	CHECK(st_bbs_sort_field_normalize(ST_BBS_SORT_ENCODING + 1) == ST_BBS_SORT_NONE);
	CHECK(strcmp(st_bbs_sort_field_name(ST_BBS_SORT_ENCODING), "Encoding") == 0);
	CHECK(!st_bbs_sort_field_reversed(ST_BBS_SORT_ENCODING));

	st_profile_init(&profile);
	(void)strcpy(profile.name, "Beta");
	(void)strcpy(profile.address, "beta.example");
	(void)strcpy(profile.username, "beta-user");
	(void)strcpy(profile.password, "beta-password");
	(void)strcpy(profile.system_password, "system-password");
	(void)strcpy(profile.comment, "round trip");
	(void)strcpy(profile.wren_scripts, "one,two");
	(void)strcpy(profile.terminal_name, "xterm-test");
	(void)strcpy(profile.tls_psk_identity, "client");
	(void)strcpy(profile.tls_psk, "00112233");
	profile.connection_type          = ST_CONNECTION_TELNET_TLS;
	profile.port                     = 992;
	profile.screen_mode              = ST_SCREEN_MODE_PRESTEL;
	profile.flow_control             = ST_PROFILE_FLOW_NONE;
	profile.data_bits                = 7;
	profile.stop_bits                = 2;
	profile.parity                   = ST_PROFILE_PARITY_ODD;
	profile.music                    = ST_PROFILE_MUSIC_ALL;
	profile.address_family           = ST_ADDRESS_FAMILY_IPV6;
	profile.graphics_mode            = ST_GRAPHICS_RIP_3;
	profile.tls_psk_version          = ST_TLS_VERSION_1_2;
	profile.tls_version_floor        = ST_TLS_VERSION_1_2;
	profile.hide_status              = true;
	profile.hide_popups              = true;
	profile.force_lcf                = true;
	profile.yellow_is_yellow         = true;
	profile.expand_lf                = true;
	profile.sftp_public_key          = true;
	profile.ssh_allow_aes128_cbc     = true;
	profile.ssh_accept_early_data    = true;
	profile.telnet_no_binary         = true;
	profile.telnet_force_binary      = true;
	profile.defer_telnet_negotiation = true;
	profile.bps_rate                 = UINT32_MAX;
	profile.sort_order               = 7;
	profile.palette[0]               = 0x112233;
	profile.palette[1]               = 0xabcdef;
	profile.palette_size             = 2;
	for (size_t i = 0; i < 20; ++i)
		profile.ssh_fingerprint[i] = (uint8_t)i;
	profile.ssh_fingerprint_size = 20;
	CHECK(write_text(shared,
		  "[Alpha]\nAddress=shared.example\n[Shared]\n"
		  "Address=z-externally.example\n[STRASSE]\n"
		  "Address=unicode-shared.example\n")
	      == 0);
	CHECK(st_bbs_list_add(first, &profile, &mutation) == 0);
	CHECK(st_bbs_list_count(first) == 4);
	CHECK(strcmp(st_bbs_list_find(first, "Shared")->profile->address, "z-externally.example") == 0);
	CHECK(st_bbs_list_find(first, "Alpha")->source == ST_BBS_SOURCE_PERSONAL);
	CHECK(st_bbs_list_sort(first, NULL, 0) == 0);
	st_profile_init(&other);
	CHECK(copy_named(&other, first, "Beta") == 0);
	CHECK(st_bbs_list_update(first, "Beta", &other, NULL) == 0);
	st_profile_dispose(&other);
	CHECK(strcmp(st_bbs_list_at(first, 0)->profile->name, "Alpha") == 0);
	CHECK(write_text(shared,
		  "[Alpha]\nAddress=shared.example\n[Shared]\n"
		  "Address=y-externally.example\n[STRASSE]\n"
		  "Address=unicode-shared.example\n")
	      == 0);
	st_profile_init(&other);
	CHECK(copy_named(&other, first, "Beta") == 0);
	CHECK(st_bbs_list_update(first, "Beta", &other, NULL) == 0);
	st_profile_dispose(&other);
	CHECK(strcmp(st_bbs_list_find(first, "Shared")->profile->address, "y-externally.example") == 0);
	st_profile_init(&other);
	CHECK(copy_named(&other, first, "Beta") == 0);
	(void)strcpy(other.name, "Shared");
	CHECK(st_bbs_list_update(first, "Beta", &other, NULL) == 0);
	CHECK(st_bbs_list_count(first) == 3);
	CHECK(st_bbs_list_find(first, "Shared")->source == ST_BBS_SOURCE_PERSONAL);
	(void)strcpy(other.name, "Beta");
	CHECK(st_bbs_list_update(first, "Shared", &other, NULL) == 0);
	CHECK(st_bbs_list_count(first) == 4);
	CHECK(st_bbs_list_find(first, "Shared")->source == ST_BBS_SOURCE_SHARED);
	st_profile_dispose(&other);
	st_profile_init(&other);
	CHECK(copy_named(&other, first, "Beta") == 0);
	(void)strcpy(other.name, "bEtA");
	CHECK(st_bbs_list_update(first, "Beta", &other, NULL) == 0);
	CHECK(st_bbs_list_reload(first) == 0);
	CHECK(strcmp(st_bbs_list_find(first, "Beta")->profile->name, "bEtA") == 0);
	(void)strcpy(other.name, "Beta");
	CHECK(st_bbs_list_update(first, "bEtA", &other, NULL) == 0);
	st_profile_dispose(&other);
	st_profile_init(&other);
	CHECK(copy_named(&other, first, "Alpha") == 0);
	(void)strcpy(other.name, "Delta");
	CHECK(st_bbs_list_update(first, "Alpha", &other, NULL) == 0);
	CHECK(!strcmp(st_bbs_list_find(first, "Alpha")->profile->address, "old.example"));
	CHECK(st_bbs_list_diagnostic_count(first) == 0);
	CHECK(file_contains(personal, "Unknown=keep"));
	CHECK(st_bbs_list_remove(first, "Alpha", NULL) == 0);
	CHECK(st_bbs_list_find(first, "Alpha")->source == ST_BBS_SOURCE_SHARED);
	(void)strcpy(other.name, "Alpha");
	CHECK(st_bbs_list_update(first, "Delta", &other, NULL) == 0);
	CHECK(st_bbs_list_find(first, "Alpha")->source == ST_BBS_SOURCE_PERSONAL);
	st_profile_dispose(&other);
	{
		const int fields[] = {ST_BBS_SORT_ADDRESS};

		CHECK(st_bbs_list_sort(first, fields, 1) == 0);
		CHECK(strcmp(st_bbs_list_at(first, 0)->profile->name, "Beta") == 0);
	}
	st_profile_dispose(&profile);

	CHECK(st_bbs_list_open(&second, &paths, NULL, 0) == 0);
	st_profile_init(&profile);
	st_profile_init(&other);
	CHECK(copy_named(&profile, first, "Beta") == 0);
	CHECK(copy_named(&other, second, "Beta") == 0);
	(void)strcpy(profile.address, "new-address.example");
	CHECK(st_bbs_list_update(first, "Beta", &profile, NULL) == 0);
	CHECK(st_bbs_list_find(first, "Alpha")->source == ST_BBS_SOURCE_PERSONAL);
	(void)strcpy(other.password, "stale-password");
	CHECK(st_bbs_list_update(second, "Beta", &other, NULL) == IO_ERROR_CONFLICT);
	struct st_bbs_password_removal stale = {&other, "stale-password", false};
	CHECK(st_bbs_list_clear_passwords(second, &stale, 1) == IO_ERROR_CONFLICT);
	(void)strcpy(other.password, profile.password);
	(void)strcpy(other.username, "new-user");
	CHECK(st_bbs_list_update(second, "Beta", &other, NULL) == 0);
	st_profile_dispose(&profile);
	st_profile_dispose(&other);
	CHECK(st_bbs_list_reload(first) == 0);
	CHECK(st_bbs_list_find(first, "Alpha")->source == ST_BBS_SOURCE_PERSONAL);
	CHECK(strcmp(st_bbs_list_at(first, 0)->profile->name, "Beta") == 0);
	entry = st_bbs_list_find(first, "Beta");
	CHECK(strcmp(entry->profile->address, "new-address.example") == 0);
	CHECK(strcmp(entry->profile->username, "new-user") == 0);

	CHECK(st_bbs_list_reload(second) == 0);
	st_profile_init(&profile);
	st_profile_init(&other);
	CHECK(copy_named(&profile, first, "Beta") == 0);
	CHECK(copy_named(&other, second, "Beta") == 0);
	(void)strcpy(profile.address, "winner.example");
	(void)strcpy(other.address, "loser.example");
	CHECK(st_bbs_list_update(first, "Beta", &profile, NULL) == 0);
	CHECK(st_bbs_list_find(first, "Alpha")->source == ST_BBS_SOURCE_PERSONAL);
	CHECK(st_bbs_list_update(second, "Beta", &other, NULL) == IO_ERROR_CONFLICT);
	CHECK(st_bbs_list_remove(second, "Beta", NULL) == IO_ERROR_CONFLICT);
	st_profile_dispose(&profile);
	st_profile_dispose(&other);
	CHECK(st_bbs_list_reload(second) == 0);
	st_profile_init(&profile);
	(void)strcpy(profile.name, "Concurrent");
	(void)strcpy(profile.address, "concurrent.example");
	CHECK(st_bbs_list_add(second, &profile, NULL) == 0);
	st_profile_dispose(&profile);
	st_profile_init(&profile);
	CHECK(copy_named(&profile, first, "Beta") == 0);
	(void)strcpy(profile.comment, "preserve concurrent addition");
	CHECK(st_bbs_list_update(first, "Beta", &profile, NULL) == 0);
	CHECK(st_bbs_list_find(first, "Concurrent") != NULL);
	CHECK(st_bbs_list_remove(first, "Concurrent", NULL) == 0);
	st_profile_dispose(&profile);

	(void)snprintf(cache_item, sizeof(cache_item),
	    "%s/[u18-f44e64e75f3948e9f73f8dfa94721c4ce8cbb4f265c4790c702b2d41cfbf2753]/nested", cache);
	CHECK(fs_create_directories(cache_item) == 0);
	(void)snprintf(cache_item, sizeof(cache_item),
	    "%s/[u18-f44e64e75f3948e9f73f8dfa94721c4ce8cbb4f265c4790c702b2d41cfbf2753]/nested/item", cache);
	CHECK(write_text(cache_item, "cached") == 0);
	st_profile_init(&profile);
	CHECK(copy_named(&profile, first, "Beta") == 0);
	(void)strcpy(profile.name, "Gamma");
	CHECK(st_bbs_list_update(first, "Beta", &profile, NULL) == 0);
	(void)snprintf(cache_item, sizeof(cache_item),
	    "%s/[u18-f44e64e75f3948e9f73f8dfa94721c4ce8cbb4f265c4790c702b2d41cfbf2753]", cache);
	CHECK(fs_get_link_info(&info, cache_item) == IO_ERROR_NOT_FOUND);
	(void)snprintf(cache_item, sizeof(cache_item),
	    "%s/[u18-be9d587defa1f0c09ef49eb17e206983a5f8f8289e4281860bd0ee5a19592c67]/nested/item", cache);
	CHECK(fs_get_info(&info, cache_item) == 0 && info.kind == FS_ENTRY_FILE);
	st_profile_dispose(&profile);
	st_profile_init(&profile);
	CHECK(copy_named(&profile, first, "Gamma") == 0);
	(void)strcpy(profile.name, "Beta");
	CHECK(st_bbs_list_update(first, "Gamma", &profile, NULL) == 0);
	st_profile_dispose(&profile);

	(void)snprintf(cache_item, sizeof(cache_item),
	    "%s/[u18-8ed3f6ad685b959ead7022518e1af76cd816f8e8ec7ccdda1ed4018e8f2223f8]/nested", cache);
	CHECK(fs_create_directories(cache_item) == 0);
	status = st_bbs_list_remove(first, "Alpha", NULL);
	CHECK(status == 0);
	(void)snprintf(cache_item, sizeof(cache_item),
	    "%s/[u18-8ed3f6ad685b959ead7022518e1af76cd816f8e8ec7ccdda1ed4018e8f2223f8]", cache);
	CHECK(fs_get_link_info(&info, cache_item) == IO_ERROR_NOT_FOUND);
	entry = st_bbs_list_find(first, "Alpha");
	CHECK(entry != NULL && entry->source == ST_BBS_SOURCE_SHARED);
	(void)snprintf(cache_item, sizeof(cache_item),
	    "%s/[u18-0000000000000000000000000000000000000000000000000000000000000000]/nested", cache);
	CHECK(fs_create_directories(cache_item) == 0);
	CHECK(st_bbs_list_sweep_orphan_caches(first) == 0);
	(void)snprintf(cache_item, sizeof(cache_item),
	    "%s/[u18-0000000000000000000000000000000000000000000000000000000000000000]", cache);
	CHECK(fs_get_link_info(&info, cache_item) == IO_ERROR_NOT_FOUND);
	(void)snprintf(cache_item, sizeof(cache_item),
	    "%s/[u18-f44e64e75f3948e9f73f8dfa94721c4ce8cbb4f265c4790c702b2d41cfbf2753]", cache);
	CHECK(fs_get_info(&info, cache_item) == 0 && info.kind == FS_ENTRY_DIRECTORY);
	CHECK(fs_get_info(&info, system_cache) == 0 && info.kind == FS_ENTRY_DIRECTORY);
	st_profile_init(&profile);
	CHECK(copy_named(&profile, first, "Beta") == 0);
	strcpy(profile.password, "remove-me");
	strcpy(profile.system_password, "remove-system");
	profile.password_ref = strdup("retained-link");
	CHECK(profile.password_ref && st_bbs_list_update(first, "Beta", &profile, NULL) == 0);
	st_profile_dispose(&profile);
	crypto.cost_log2 = 8;
	status           = st_bbs_list_rewrite_encryption(first, &crypto, password, sizeof(password) - 1);
	CHECK(status == 0 || status == IO_ERROR_NOT_SUPPORTED);
	if (status == 0) {
		CHECK(st_bbs_list_picker_key(first, picker_key, &picker_key_available) == 0);
		CHECK(picker_key_available);
	}
	st_bbs_list_close(second);
	second = NULL;
	st_bbs_list_close(first);
	first = NULL;
	CHECK(st_bbs_list_open(&verify, &paths, status == 0 ? password : NULL,
		  status == 0 ? sizeof(password) - 1 : 0)
	      == 0);
	CHECK(st_bbs_list_crypto_info(verify)->format == (status == 0 ? ST_LIST_CRYPTO_V2 : ST_LIST_CRYPTO_PLAIN));
	CHECK(st_bbs_list_picker_key(verify, reopened_picker_key, &picker_key_available) == 0);
	CHECK(picker_key_available == (status == 0));
	if (status == 0)
		CHECK(memcmp(picker_key, reopened_picker_key, sizeof(picker_key)) == 0);
	CHECK(st_bbs_list_find(verify, "Beta") != NULL);
	entry = st_bbs_list_find(verify, "Beta");
	CHECK(entry->profile->connection_type == ST_CONNECTION_TELNET_TLS);
	CHECK(entry->profile->port == 992);
	CHECK(entry->profile->screen_mode == ST_SCREEN_MODE_PRESTEL);
	CHECK(entry->profile->flow_control == ST_PROFILE_FLOW_NONE);
	CHECK(entry->profile->data_bits == 7 && entry->profile->stop_bits == 2);
	CHECK(entry->profile->parity == ST_PROFILE_PARITY_ODD);
	CHECK(entry->profile->tls_psk_version == ST_TLS_VERSION_1_2);
	CHECK(entry->profile->palette_size == 2 && entry->profile->palette[1] == 0xabcdef);
	CHECK(entry->profile->ssh_fingerprint_size == 20 && entry->profile->ssh_fingerprint[19] == 19);
	CHECK(
	    entry->profile->hide_status && entry->profile->expand_lf && entry->profile->defer_telnet_negotiation);
	CHECK(entry->profile->telnet_force_binary);
	CHECK(entry->profile->password_ref && !strcmp(entry->profile->password_ref, "retained-link"));
	CHECK(!strcmp(entry->profile->password, "remove-me"));
	struct st_bbs_password_removal removal = {entry->profile, "different", false};
	CHECK(st_bbs_list_clear_passwords(verify, &removal, 1) == IO_ERROR_CONFLICT);
	removal.verified = "remove-me";
	CHECK(st_bbs_list_clear_passwords(verify, &removal, 1) == 0);
	entry = st_bbs_list_find(verify, "Beta");
	CHECK(!entry->profile->password[0] && !strcmp(entry->profile->system_password, "remove-system"));
	CHECK(entry->profile->password_ref && !strcmp(entry->profile->password_ref, "retained-link"));
	CHECK(st_bbs_list_crypto_info(verify)->format == (status == 0 ? ST_LIST_CRYPTO_V2 : ST_LIST_CRYPTO_PLAIN));
	if (status == 0) {
		const struct st_list_crypto_options plain = {
		    .cipher = ST_LIST_CIPHER_NONE,
		};

		CHECK(st_bbs_list_rewrite_encryption(verify, &plain, password, sizeof(password) - 1) == 0);
		CHECK(st_bbs_list_picker_key(verify, reopened_picker_key, &picker_key_available) == 0);
		CHECK(!picker_key_available);
		CHECK(!file_contains(personal, "WrenPickerHmacKey"));
	}
	st_bbs_list_close(verify);
	verify = NULL;
	static const char duplicates[] =
	    "Password=keep-default\nSystemPassword=keep-default2\n"
	    "[Repeat]\nPassword=keep-hidden\n[Repeat]\nPassword=keep1\nPassword=keep2\n"
	    "PasswordRef=keep-link\n[Gateway]\nConnectionType=SSHNA\nPassword=keep-user\n"
	    "SystemPassword=remove-me\nSystemPasswordRef=system-link\n"
	    "[Launch]\nConnectionType=MBBSGhost\nPassword=keep-program\nSystemPassword=keep-other\n"
	    "[Broker]\nConnectionType=MQTT\nPassword=keep-broker\n";
	CHECK(!fs_replace_file(personal, duplicates, sizeof(duplicates) - 1));
	CHECK(!st_bbs_list_open(&verify, &paths, NULL, 0));
	CHECK(st_bbs_list_check_passwords(verify) == IO_ERROR_PERMISSION_DENIED);
	removal.profile = st_bbs_list_find(verify, "Gateway")->profile;
	removal.system = true;
	CHECK(!st_bbs_list_clear_passwords(verify, &removal, 1));
	CHECK(!file_contains(personal, "remove-me") && file_contains(personal, "system-link"));
	CHECK(file_contains(personal, "keep-user") && file_contains(personal, "keep-program"));
	CHECK(file_contains(personal, "keep-hidden") && file_contains(personal, "keep1"));
	CHECK(file_contains(personal, "keep-default") && file_contains(personal, "keep-broker"));
	CHECK(file_contains(personal, "keep-other") && file_contains(personal, "keep-link"));
	st_bbs_list_close(verify);
	verify = NULL;
	CHECK(!write_text(personal, "[Gateway]\nConnectionType=SSHNA\nPassword=user\n"
	    "[Launch]\nConnectionType=MBBSGhost\nPassword=program\n"));
	CHECK(!st_bbs_list_open(&verify, &paths, NULL, 0));
	CHECK(!st_bbs_list_check_passwords(verify));
	st_bbs_list_close(verify);
	verify = NULL;
	CHECK(!write_text(personal, "[Twice]\nPassword=first\nPassword=second\nPasswordRef=link\n"));
	CHECK(!st_bbs_list_open(&verify, &paths, NULL, 0));
	removal.profile = st_bbs_list_find(verify, "Twice")->profile;
	removal.system = false;
	removal.verified = removal.profile->password;
	CHECK(st_bbs_list_clear_passwords(verify, &removal, 1) == IO_ERROR_CONFLICT);
	CHECK(file_contains(personal, "Password=first") && file_contains(personal, "Password=second"));
	st_bbs_list_close(verify);
	verify = NULL;
	CHECK(!write_text(personal, "[Hidden]\nPassword=private\nPassword=\n"));
	CHECK(!st_bbs_list_open(&verify, &paths, NULL, 0));
	CHECK(st_bbs_list_check_passwords(verify) == IO_ERROR_PERMISSION_DENIED);
	st_bbs_list_close(verify);
	verify = NULL;
	CHECK(!write_text(personal, ""));
	CHECK(!st_bbs_list_open(&verify, &paths, NULL, 0));
	st_settings.require_system_passwords = true;
	st_profile_init(&profile);
	strcpy(profile.name, "Policy");
	strcpy(profile.password, "private");
	CHECK(st_bbs_list_add(verify, &profile, NULL) == IO_ERROR_PERMISSION_DENIED);
	CHECK(st_bbs_list_set_defaults(verify, &profile) == IO_ERROR_PERMISSION_DENIED);
	profile.password[0] = 0;
	CHECK(!st_bbs_list_add(verify, &profile, NULL));
	strcpy(profile.system_password, "private");
	CHECK(st_bbs_list_update(verify, "Policy", &profile, NULL) == IO_ERROR_PERMISSION_DENIED);
	CHECK(!file_contains(personal, "private"));
	st_settings.require_system_passwords = false;
	st_profile_dispose(&profile);
	st_bbs_list_close(verify);

	(void)snprintf(cache_item, sizeof(cache_item), "%s/Beta/nested/item", cache);
	(void)fs_remove_file(cache_item);
	(void)snprintf(cache_item, sizeof(cache_item), "%s/Beta/nested", cache);
	(void)fs_remove_directory(cache_item);
	(void)snprintf(cache_item, sizeof(cache_item), "%s/Beta", cache);
	(void)fs_remove_directory(cache_item);
	(void)fs_remove_file(personal);
	(void)snprintf(lock_path, sizeof(lock_path), "%s.lock", personal);
	(void)fs_remove_file(lock_path);
	(void)fs_remove_file(shared);
	(void)fs_remove_directory(system_cache);
	(void)fs_remove_directory(cache);
	(void)fs_remove_directory(ST_BBS_TEST_DIRECTORY);
	return 0;
}
