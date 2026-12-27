# Copyright (c) 2026 Stephen Hurd
# SPDX-License-Identifier: BSD-2-Clause

cmake_minimum_required(VERSION 3.22)

include("${CMAKE_CURRENT_LIST_DIR}/../../../cmake/SynctermTestRunner.cmake")

include("${CMAKE_CURRENT_LIST_DIR}/../../../cmake/SynctermAtomics.cmake")

if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
	project(STWrenHost LANGUAGES C)
	include("${CMAKE_CURRENT_LIST_DIR}/../../../cmake/SynctermCStandard.cmake")
endif()

set(_st_wren_scripts
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/ddofx_editor.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/syncterm.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/package_manifest.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/package_manager.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/menu_packages.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/syncterm_menu.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/syncterm_picker.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/picker_bootstrap.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/wren_console.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/sftp_queue.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/sftp_app.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/transfer_app.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/transfer_pick.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/pixel_vm_test.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/menu_password.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/log_help.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/menu_bbs_editor.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/menu_palette_picker.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/history_viewport.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/menu_scrollback.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/menu_settings_ui.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/menu_sort_profiles.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/menu_theme_editor.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/menu_ui.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/ui.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/ui_app.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/menu_dos.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/menu_dos_forms.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/ui_button.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/ui_checkbox.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/ui_color_picker.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/ui_date_picker.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/ui_draw.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/ui_form.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/ui_help.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/ui_input.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/ui_emoji_picker.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/emoji_pick.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/ui_list.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/ui_logview.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/ui_markdown.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/ui_menubar.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/ui_pane.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/connection_picker.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/ui_picker.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/ui_popup.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/ui_progress.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/ui_radio.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/ui_spinbox.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/ui_statusbar.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/ui_style.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/ui_widget.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/auto/menu/menu_host_ui.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/auto/menu/main_menu.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/auto/picker/file_picker.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/auto/connected/connected.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/auto/connected/capture_menu.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/auto/connected/console.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/auto/connected/disconnect_flow.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/auto/connected/font_pick.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/auto/connected/keys_default.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/auto/connected/music_menu.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/auto/connected/online_menu.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/auto/connected/scrollback_view.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/auto/connected/session_log.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/auto/connected/sftp_queue_init.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/auto/connected/sftp_pubkey.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/auto/connected/status_default.wren
	${CMAKE_CURRENT_SOURCE_DIR}/../../../scripts/auto/connected/transfer_init.wren)

set(_st_wren_embedded ${CMAKE_CURRENT_BINARY_DIR}/embedded_wren.c)
if(WIN32)
	set(_st_wren_directory_fs wren_picker_fs_windows.c)
else()
	set(_st_wren_directory_fs wren_picker_fs_posix.c)
endif()
add_custom_command(OUTPUT ${_st_wren_embedded}
	COMMAND ${CMAKE_COMMAND} -DOUTPUT=${_st_wren_embedded}
		-P ${CMAKE_CURRENT_SOURCE_DIR}/GenerateEmbeddedWren.cmake
		${_st_wren_scripts}
	DEPENDS ${_st_wren_scripts}
		${CMAKE_CURRENT_LIST_FILE}
		${CMAKE_CURRENT_SOURCE_DIR}/GenerateEmbeddedWren.cmake
	VERBATIM)

include("${CMAKE_CURRENT_SOURCE_DIR}/GenerateLicenses.cmake")

include("${CMAKE_CURRENT_LIST_DIR}/../../../cmake/SynctermBuildFeatures.cmake")
syncterm_generate_build_features()

add_library(st_wren_host STATIC
	wren_host.c
	wren_foreign.c
	wren_number.c
	wren_session.c
	wren_bbs_model.c
	wren_bind_core.c
	wren_bind_won.c
	wren_bind_fs.c
	wren_bind_zip.c
	wren_package_manifest.c
	wren_packages.c
	wren_package_commit.c
	wren_package_ui.c
	wren_bind_digest.c
	wren_bind_hyperlinks.c
	wren_sftp.c
	wren_async.c
	wren_cleanup.c
	wren_bind_status.c
	wren_bind_session.c
	wren_bind_xfer.c
	wren_bind_pixels.c
	wren_repl.c
	wren_bind_menu.c
	${_st_license_output}
	wren_selection.c
	wren_links.c
	wren_directory.c
	wren_scripts.c
	wren_picker.c
	${_st_wren_directory_fs}
	${_st_wren_embedded})
target_include_directories(st_wren_host
	PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
	PRIVATE ${CMAKE_CURRENT_BINARY_DIR} "${PROJECT_BINARY_DIR}/syncterm-generated")
target_include_directories(st_wren_host SYSTEM PRIVATE
	${CMAKE_CURRENT_SOURCE_DIR}/../wren_vm/vm)
syncterm_target_atomics(st_wren_host)
target_link_libraries(st_wren_host
	PUBLIC st_console st_cterm st_app_paths st_profile st_screen_mode st_session_history
		st_hyperlink st_sftp_client
	PRIVATE syncterm_threads st_wren_vm st_re1 st_transfer st_term st_rip3_storage st_connection st_codepage st_utf8 st_unicode_text st_unicode_width
		st_unicode_compare st_emoji_catalog st_language
		st_bbs_list st_password st_http st_audio st_audio_file st_ooii
		st_fonts st_font_catalog st_settings st_theme st_time st_pixel_image st_serial
		syncterm_io_error syncterm_path syncterm_file_map
		syncterm_string_compat syncterm_filesystem
		syncterm_value_convert st_consent_token st_crypto syncterm_str_list st_webget st_file_lock st_hex syncterm_ini)
if(TARGET st_dep_libzip)
	target_link_libraries(st_wren_host PRIVATE st_dep_libzip syncterm_dynamic_library)
	target_compile_definitions(st_wren_host PRIVATE ST_WREN_HAVE_LIBZIP=1
		ST_WREN_LIBZIP_LINKED=$<NOT:$<STREQUAL:$<TARGET_PROPERTY:st_dep_libzip,ST_DEP_LINKAGE>,RUNTIME>>)
endif()
if(TARGET st_dosbox)
	target_link_libraries(st_wren_host PRIVATE st_dosbox)
	target_compile_definitions(st_wren_host PRIVATE ST_HAVE_DOSBOX)
endif()
if(SYNCTERM_ENABLE_UNIFONT)
	target_compile_definitions(st_wren_host PRIVATE ST_HAVE_UNIFONT=1)
endif()
if(WIN32)
	target_link_libraries(st_wren_host PRIVATE st_windows_utf)
endif()
set_target_properties(st_wren_host PROPERTIES
	C_STANDARD ${SYNCTERM_C_STANDARD} C_STANDARD_REQUIRED YES C_EXTENSIONS NO)

if(MSVC)
	# Use the portable C runtime APIs, not Microsoft-only _s replacements.
	target_compile_definitions(st_wren_host PRIVATE _CRT_SECURE_NO_WARNINGS)
	target_compile_options(st_wren_host PRIVATE /W4 $<$<CONFIG:Debug>:/WX>)
else()
	target_compile_options(st_wren_host PRIVATE
		-Wall -Wextra -Wpedantic $<$<CONFIG:Debug>:-Werror> -Wno-overlength-strings)
endif()

if(BUILD_TESTING)
	syncterm_add_test_case(st_host_tests st_wren_codepage_test tests/st_wren_codepage_test.c)
	target_include_directories(st_wren_codepage_test PRIVATE
		$<TARGET_PROPERTY:st_wren_host,INCLUDE_DIRECTORIES>)
	target_link_libraries(st_wren_codepage_test PRIVATE st_wren_host st_wren_vm
		st_codepage st_fonts st_font_catalog st_amiga_font syncterm_filesystem)
	target_compile_definitions(st_wren_codepage_test PRIVATE
		ST_WREN_CODEPAGE_TEST_DIRECTORY="${CMAKE_CURRENT_BINARY_DIR}/codepage-test"
		ST_WREN_CODEPAGE_TEST_SOURCE="${CMAKE_CURRENT_SOURCE_DIR}/tests/codepage.wren")
	syncterm_target_atomics(st_wren_codepage_test)
	set_target_properties(st_wren_codepage_test PROPERTIES
		C_STANDARD ${SYNCTERM_C_STANDARD} C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
	if(MSVC)
		target_compile_definitions(st_wren_codepage_test PRIVATE _CRT_SECURE_NO_WARNINGS)
		target_compile_options(st_wren_codepage_test PRIVATE /W4 $<$<CONFIG:Debug>:/WX>)
	else()
		target_compile_options(st_wren_codepage_test PRIVATE
			-Wall -Wextra -Wpedantic $<$<CONFIG:Debug>:-Werror>)
	endif()
	add_test(NAME wren_codepage COMMAND st_host_tests st_wren_codepage_test)
	set_tests_properties(wren_codepage PROPERTIES ENVIRONMENT_MODIFICATION
		"DISPLAY=unset:;WAYLAND_DISPLAY=unset:;XAUTHORITY=unset:;XDG_RUNTIME_DIR=unset:")
	syncterm_add_test_case(st_host_tests st_wren_cell_styles_test tests/st_wren_cell_styles_test.c)
	target_include_directories(st_wren_cell_styles_test PRIVATE
		$<TARGET_PROPERTY:st_wren_host,INCLUDE_DIRECTORIES>)
	target_link_libraries(st_wren_cell_styles_test PRIVATE st_wren_host st_wren_vm
		st_font_catalog syncterm_filesystem)
	target_compile_definitions(st_wren_cell_styles_test PRIVATE
		ST_WREN_CELL_STYLES_TEST_DIRECTORY="${CMAKE_CURRENT_BINARY_DIR}/cell_styles-test"
		ST_WREN_CELL_STYLES_TEST_SOURCE="${CMAKE_CURRENT_SOURCE_DIR}/tests/cell_styles.wren")
	syncterm_target_atomics(st_wren_cell_styles_test)
	set_target_properties(st_wren_cell_styles_test PROPERTIES
		C_STANDARD ${SYNCTERM_C_STANDARD} C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
	if(MSVC)
		target_compile_definitions(st_wren_cell_styles_test PRIVATE _CRT_SECURE_NO_WARNINGS)
		target_compile_options(st_wren_cell_styles_test PRIVATE /W4 $<$<CONFIG:Debug>:/WX>)
	else()
		target_compile_options(st_wren_cell_styles_test PRIVATE
			-Wall -Wextra -Wpedantic $<$<CONFIG:Debug>:-Werror>)
	endif()
	add_test(NAME wren_cell_styles COMMAND st_host_tests st_wren_cell_styles_test)
	set_tests_properties(wren_cell_styles PROPERTIES ENVIRONMENT_MODIFICATION
		"DISPLAY=unset:;WAYLAND_DISPLAY=unset:;XAUTHORITY=unset:;XDG_RUNTIME_DIR=unset:")

	add_executable(st_wren_digest_test tests/st_wren_digest_test.c
		tests/st_wren_digest_fs_test_bindings.c tests/st_wren_digest_test_bindings.c)
	target_include_directories(st_wren_digest_test PRIVATE
		$<TARGET_PROPERTY:st_wren_host,INCLUDE_DIRECTORIES>)
	set_source_files_properties(tests/st_wren_digest_fs_test_bindings.c
		tests/st_wren_digest_test_bindings.c PROPERTIES
		INCLUDE_DIRECTORIES "$<TARGET_PROPERTY:st_wren_host,INCLUDE_DIRECTORIES>"
		COMPILE_DEFINITIONS "$<TARGET_PROPERTY:st_wren_host,COMPILE_DEFINITIONS>")
	target_link_libraries(st_wren_digest_test PRIVATE st_wren_host st_wren_vm
		st_crypto syncterm_file_map syncterm_filesystem syncterm_string_compat)
	target_include_directories(st_wren_digest_test SYSTEM PRIVATE
		"${CMAKE_CURRENT_SOURCE_DIR}/../wren_vm/vm")
	target_compile_definitions(st_wren_digest_test PRIVATE
		ST_WREN_DIGEST_TEST_DIRECTORY="${CMAKE_CURRENT_BINARY_DIR}/digest-test"
		ST_WREN_DIGEST_TEST_SOURCE="${CMAKE_CURRENT_SOURCE_DIR}/tests/digest.wren")
	syncterm_target_atomics(st_wren_digest_test)
	set_target_properties(st_wren_digest_test PROPERTIES
		C_STANDARD ${SYNCTERM_C_STANDARD} C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
	if(MSVC)
		target_compile_definitions(st_wren_digest_test PRIVATE _CRT_SECURE_NO_WARNINGS)
		target_compile_options(st_wren_digest_test PRIVATE /W4 $<$<CONFIG:Debug>:/WX>)
	else()
		target_compile_options(st_wren_digest_test PRIVATE
			-Wall -Wextra -Wpedantic $<$<CONFIG:Debug>:-Werror>)
	endif()
	add_test(NAME wren_digest COMMAND st_wren_digest_test)

	add_executable(st_wren_file_truncate_test tests/st_wren_file_truncate_test.c
		tests/st_wren_file_truncate_bindings.c)
	target_include_directories(st_wren_file_truncate_test PRIVATE
		$<TARGET_PROPERTY:st_wren_host,INCLUDE_DIRECTORIES>)
	set_source_files_properties(tests/st_wren_file_truncate_bindings.c PROPERTIES
		INCLUDE_DIRECTORIES "$<TARGET_PROPERTY:st_wren_host,INCLUDE_DIRECTORIES>"
		COMPILE_DEFINITIONS "$<TARGET_PROPERTY:st_wren_host,COMPILE_DEFINITIONS>")
	target_link_libraries(st_wren_file_truncate_test PRIVATE st_wren_host st_wren_vm
		syncterm_filesystem syncterm_string_compat)
	target_include_directories(st_wren_file_truncate_test SYSTEM PRIVATE
		"${CMAKE_CURRENT_SOURCE_DIR}/../wren_vm/vm")
	target_compile_definitions(st_wren_file_truncate_test PRIVATE
		ST_WREN_TRUNCATE_TEST_DIRECTORY="${CMAKE_CURRENT_BINARY_DIR}/truncate-test"
		ST_WREN_TRUNCATE_TEST_SOURCE="${CMAKE_CURRENT_SOURCE_DIR}/tests/file_truncate.wren")
	syncterm_target_atomics(st_wren_file_truncate_test)
	set_target_properties(st_wren_file_truncate_test PROPERTIES
		C_STANDARD ${SYNCTERM_C_STANDARD} C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
	if(MSVC)
		target_compile_definitions(st_wren_file_truncate_test PRIVATE _CRT_SECURE_NO_WARNINGS)
		target_compile_options(st_wren_file_truncate_test PRIVATE /W4 $<$<CONFIG:Debug>:/WX>)
	else()
		target_compile_options(st_wren_file_truncate_test PRIVATE
			-Wall -Wextra -Wpedantic $<$<CONFIG:Debug>:-Werror>)
	endif()
	add_test(NAME wren_file_truncate COMMAND st_wren_file_truncate_test)
	set_tests_properties(wren_file_truncate PROPERTIES ENVIRONMENT_MODIFICATION
		"DISPLAY=unset:;WAYLAND_DISPLAY=unset:;XAUTHORITY=unset:;XDG_RUNTIME_DIR=unset:")

	add_executable(st_wren_settings_menu_test tests/st_wren_settings_menu_test.c
		tests/st_wren_menu_test_bindings.c)
	set_source_files_properties(tests/st_wren_menu_test_bindings.c PROPERTIES
		INCLUDE_DIRECTORIES "$<TARGET_PROPERTY:st_wren_host,INCLUDE_DIRECTORIES>"
		COMPILE_DEFINITIONS "$<TARGET_PROPERTY:st_wren_host,COMPILE_DEFINITIONS>")
	target_include_directories(st_wren_settings_menu_test SYSTEM PRIVATE
		${CMAKE_CURRENT_SOURCE_DIR}/../wren_vm/vm)
	target_link_libraries(st_wren_settings_menu_test PRIVATE st_wren_host
		st_wren_vm st_bbs_list st_settings st_fonts st_session_history st_audio st_theme
		st_crypto syncterm_filesystem)
	target_compile_definitions(st_wren_settings_menu_test PRIVATE
		ST_WREN_SETTINGS_TEST_DIRECTORY="${CMAKE_CURRENT_BINARY_DIR}/settings-menu-test"
		ST_WREN_SETTINGS_SOURCE_DIRECTORY="${CMAKE_CURRENT_SOURCE_DIR}/../../..")
	set_target_properties(st_wren_settings_menu_test PROPERTIES
		C_STANDARD ${SYNCTERM_C_STANDARD} C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
	if(MSVC)
		target_compile_definitions(st_wren_settings_menu_test PRIVATE _CRT_SECURE_NO_WARNINGS)
		target_compile_options(st_wren_settings_menu_test PRIVATE /W4 $<$<CONFIG:Debug>:/WX>)
	else()
		target_compile_options(st_wren_settings_menu_test PRIVATE -Wall -Wextra -Wpedantic $<$<CONFIG:Debug>:-Werror>)
	endif()
	add_test(NAME wren_settings_runtime COMMAND st_wren_settings_menu_test)
	set_tests_properties(wren_settings_runtime PROPERTIES TIMEOUT 120)

	include("${CMAKE_CURRENT_LIST_DIR}/../../../cmake/SynctermCheckC17Source.cmake")
	set(_st_wren_saved_required_definitions ${CMAKE_REQUIRED_DEFINITIONS})
	if(NOT WIN32)
		if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
			list(APPEND CMAKE_REQUIRED_DEFINITIONS -D_GNU_SOURCE)
		endif()
		syncterm_check_c17_source([=[
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>
int main(void)
{
	int master = posix_openpt(O_RDWR | O_NOCTTY);
	char *name;
	if (master < 0 || grantpt(master) != 0 || unlockpt(master) != 0)
		return 1;
	name = ptsname(master);
	return name == 0 || close(master) != 0;
}
]=] ST_WREN_TEST_HAVE_PTY)
	else()
		set(ST_WREN_TEST_HAVE_PTY 0)
	endif()
	set(CMAKE_REQUIRED_DEFINITIONS ${_st_wren_saved_required_definitions})

	add_executable(st_wren_host_test tests/st_wren_host_test.c
		tests/st_wren_transfer_test_bindings.c tests/st_wren_session_test_bindings.c
		tests/st_wren_screen_core_test_bindings.c tests/st_wren_screen_pixels_test_bindings.c
		tests/st_wren_screen_menu_test_bindings.c)
	set_source_files_properties(tests/st_wren_transfer_test_bindings.c
		tests/st_wren_session_test_bindings.c
		tests/st_wren_screen_core_test_bindings.c tests/st_wren_screen_pixels_test_bindings.c
		tests/st_wren_screen_menu_test_bindings.c PROPERTIES
		INCLUDE_DIRECTORIES "$<TARGET_PROPERTY:st_wren_host,INCLUDE_DIRECTORIES>"
		COMPILE_DEFINITIONS "$<TARGET_PROPERTY:st_wren_host,COMPILE_DEFINITIONS>")
	target_include_directories(st_wren_host_test SYSTEM PRIVATE
		"${CMAKE_CURRENT_SOURCE_DIR}/../wren_vm/vm")
	if(NOT WIN32 AND NOT CMAKE_CROSSCOMPILING)
		find_package(Python3 QUIET COMPONENTS Interpreter)
		if(Python3_Interpreter_FOUND)
			configure_file(tests/rip-peer.py rip-peer.py COPYONLY)
			target_compile_definitions(st_wren_host_test PRIVATE
				ST_RIP_TEST_PYTHON="${Python3_EXECUTABLE}")
		endif()
	endif()
	target_link_libraries(st_wren_host_test PRIVATE st_wren_host st_skypix
		st_wren_vm st_settings st_theme st_time st_bbs_list st_audio st_term st_language st_transfer
		st_consent_token
		syncterm_filesystem syncterm_string_compat
		syncterm_threads st_audio_file st_pixel_image st_list_crypto st_crypto)
	syncterm_target_atomics(st_wren_host_test)
	target_compile_definitions(st_wren_host_test PRIVATE
		ST_WREN_TEST_SECRET=$<NOT:$<STREQUAL:$<TARGET_PROPERTY:st_password,ST_SECRET_PROVIDER>,unavailable>>
		ST_WREN_TEST_DOSBOX=$<TARGET_EXISTS:st_dosbox>
		ST_WREN_TEST_LIBZIP=$<BOOL:${ST_DEP_LIBZIP_TARGET}>
		ST_WREN_TEST_LIBZIP_LINKAGE="$<$<BOOL:${ST_DEP_LIBZIP_TARGET}>:${ST_DEP_LIBZIP_MODE}>"
		ST_WREN_TEST_OPENMPT=$<TARGET_EXISTS:st_dep_openmpt>
		ST_WREN_TEST_GLX=$<BOOL:$<TARGET_PROPERTY:st_console,SYNCTERM_CONFIG_ST_CONSOLE_HAVE_GLX>>
		ST_WREN_TEST_EGL=$<BOOL:$<TARGET_PROPERTY:st_console,SYNCTERM_CONFIG_ST_CONSOLE_HAVE_WAYLAND_EGL>>
		ST_WREN_TEST_WAYLAND_CURSOR_THEME=$<BOOL:$<TARGET_PROPERTY:st_console,SYNCTERM_CONFIG_ST_CONSOLE_HAVE_WAYLAND_CURSOR_THEME>>
		ST_WREN_TEST_WAYLAND_CURSOR_SHAPE=$<BOOL:$<TARGET_PROPERTY:st_console,SYNCTERM_CONFIG_ST_CONSOLE_HAVE_WAYLAND_CURSOR_SHAPE>>
		ST_WREN_TEST_XKBCOMMON=$<BOOL:$<TARGET_PROPERTY:st_console,SYNCTERM_CONFIG_ST_CONSOLE_HAVE_WAYLAND>>
		ST_WREN_TEST_TERMINFO=$<BOOL:$<TARGET_PROPERTY:st_console,SYNCTERM_CONFIG_ST_CONSOLE_HAVE_TERMINFO>>
		ST_WREN_TEST_XINPUT=$<BOOL:$<TARGET_PROPERTY:st_controller,SYNCTERM_CONFIG_ST_CONTROLLER_XINPUT>>
		ST_WREN_TEST_HIDAPI=$<BOOL:$<TARGET_PROPERTY:st_controller,SYNCTERM_CONFIG_ST_CONTROLLER_HIDAPI>>
		ST_WREN_TEST_LIBUSB=$<BOOL:$<TARGET_PROPERTY:st_controller,SYNCTERM_CONFIG_ST_CONTROLLER_LIBUSB>>
		ST_WREN_TEST_EVDEV=$<BOOL:$<TARGET_PROPERTY:st_controller,SYNCTERM_CONFIG_ST_CONTROLLER_EVDEV>>
		ST_WREN_TEST_DIRECTORY="${CMAKE_CURRENT_BINARY_DIR}/host-test"
		ST_WREN_TEST_HAVE_PTY=$<BOOL:${ST_WREN_TEST_HAVE_PTY}>)
	if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
		target_compile_definitions(st_wren_host_test PRIVATE _GNU_SOURCE)
	endif()
	if(SYNCTERM_ENABLE_UNIFONT)
		target_compile_definitions(st_wren_host_test PRIVATE
			ST_HAVE_UNIFONT=1)
	endif()
	set_target_properties(st_wren_host_test PROPERTIES
		C_STANDARD ${SYNCTERM_C_STANDARD} C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
	if(MSVC)
		target_compile_definitions(st_wren_host_test PRIVATE _CRT_SECURE_NO_WARNINGS)
		target_compile_options(st_wren_host_test PRIVATE /W4 $<$<CONFIG:Debug>:/WX>)
	else()
		target_compile_options(st_wren_host_test PRIVATE
			-Wall -Wextra -Wpedantic $<$<CONFIG:Debug>:-Werror>)
	endif()
	add_test(NAME wren_host COMMAND st_wren_host_test)
	add_test(NAME wren_menu_contract COMMAND st_wren_host_test --menu-only)
	set_tests_properties(wren_host wren_menu_contract PROPERTIES
		RESOURCE_LOCK wren_host_files TIMEOUT 600)
	if(TARGET st_connection_ssh_fixture)
		target_sources(st_wren_host_test PRIVATE tests/st_wren_sftp_live_test.c)
		target_compile_definitions(st_wren_host_test PRIVATE ST_WREN_HAVE_LIVE_SFTP=1)
		target_link_libraries(st_wren_host_test PRIVATE st_consent_token st_list_crypto)
		add_dependencies(st_wren_host_test st_connection_ssh_fixture)
		add_test(NAME wren_sftp_live COMMAND st_wren_host_test $<TARGET_FILE:st_connection_ssh_fixture>)
		set_tests_properties(wren_sftp_live wren_host PROPERTIES RESOURCE_LOCK wren_host_files TIMEOUT 600)
	endif()

	syncterm_add_test_case(st_host_tests st_wren_loader_audit_test ARGS
		tests/st_wren_loader_audit_test.c)
	target_link_libraries(st_wren_loader_audit_test PRIVATE st_wren_host
		st_wren_vm st_bbs_list st_fonts st_settings syncterm_filesystem)
	target_include_directories(st_wren_loader_audit_test PRIVATE
		${CMAKE_CURRENT_BINARY_DIR})
	target_include_directories(st_wren_loader_audit_test SYSTEM PRIVATE
		${CMAKE_CURRENT_SOURCE_DIR}/../wren_vm/vm)
	set_target_properties(st_wren_loader_audit_test PROPERTIES
		C_STANDARD ${SYNCTERM_C_STANDARD} C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
	if(MSVC)
		target_compile_definitions(st_wren_loader_audit_test PRIVATE _CRT_SECURE_NO_WARNINGS)
		target_compile_options(st_wren_loader_audit_test PRIVATE /W4 $<$<CONFIG:Debug>:/WX>)
	else()
		target_compile_options(st_wren_loader_audit_test PRIVATE
			-Wall -Wextra -Wpedantic $<$<CONFIG:Debug>:-Werror>)
	endif()
	foreach(_case script-catalog settings-stale settings-save-failure
			settings-reload screen-mode core-helpers cell-colours)
		set(_directory "${CMAKE_CURRENT_BINARY_DIR}/audit-${_case}")
		file(MAKE_DIRECTORY "${_directory}")
		add_test(NAME "wren_${_case}"
			COMMAND st_host_tests st_wren_loader_audit_test "${_directory}" "${_case}")
	endforeach()
	foreach(_suite draw input logview popup help progress menu console)
		set(_directory "${CMAKE_CURRENT_BINARY_DIR}/synthetic-${_suite}")
		file(MAKE_DIRECTORY "${_directory}")
		if(_suite STREQUAL "console")
			set(_case "wren-console-suite")
		else()
			set(_case "${_suite}-suite")
		endif()
		add_test(NAME "wren_${_suite}_synthetic"
			COMMAND st_host_tests st_wren_loader_audit_test "${_directory}" "${_case}")
		set_tests_properties("wren_${_suite}_synthetic" PROPERTIES
			WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/../../.." TIMEOUT 30)
	endforeach()

	if(NOT WIN32)
		foreach(_test readdir_error directory_metadata)
			if(_test STREQUAL "readdir_error")
				set(_source tests/st_wren_picker_readdir_error_test.c)
			else()
				set(_source "tests/st_wren_${_test}_test.c")
			endif()
			add_executable("st_wren_${_test}_test"
				${_source} wren_directory.c)
			target_include_directories("st_wren_${_test}_test" PRIVATE
				${CMAKE_CURRENT_SOURCE_DIR})
			target_link_libraries("st_wren_${_test}_test" PRIVATE
				st_utf8 syncterm_filesystem syncterm_path
				syncterm_string_compat syncterm_io_error)
			set_target_properties("st_wren_${_test}_test" PROPERTIES
				C_STANDARD ${SYNCTERM_C_STANDARD} C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
			if(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
				target_compile_options("st_wren_${_test}_test" PRIVATE
					-Wall -Wextra -Wpedantic $<$<CONFIG:Debug>:-Werror>)
			endif()
		endforeach()
		set(_directory "${CMAKE_CURRENT_BINARY_DIR}/directory-error-test")
		file(MAKE_DIRECTORY "${_directory}")
		add_test(NAME wren_directory_read_error
			COMMAND st_wren_readdir_error_test "${_directory}")
		set(_directory "${CMAKE_CURRENT_BINARY_DIR}/directory-metadata-test")
		file(MAKE_DIRECTORY "${_directory}")
		add_test(NAME wren_directory_metadata
			COMMAND st_wren_directory_metadata_test "${_directory}")
	endif()

	syncterm_add_test_case(st_host_tests st_wren_picker_test tests/st_wren_picker_test.c)
	target_link_libraries(st_wren_picker_test PRIVATE st_wren_host
		st_wren_vm st_bbs_list st_settings syncterm_filesystem)
	target_compile_definitions(st_wren_picker_test PRIVATE
		ST_WREN_PICKER_TEST_DIRECTORY="${CMAKE_CURRENT_BINARY_DIR}/picker-test")
	syncterm_target_atomics(st_wren_picker_test)
	set_target_properties(st_wren_picker_test PROPERTIES
		C_STANDARD ${SYNCTERM_C_STANDARD} C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
	if(MSVC)
		target_compile_definitions(st_wren_picker_test PRIVATE _CRT_SECURE_NO_WARNINGS)
		target_compile_options(st_wren_picker_test PRIVATE /W4 $<$<CONFIG:Debug>:/WX>)
	else()
		target_compile_options(st_wren_picker_test PRIVATE
			-Wall -Wextra -Wpedantic $<$<CONFIG:Debug>:-Werror>)
	endif()
	add_test(NAME wren_picker_contract COMMAND st_host_tests st_wren_picker_test)
endif()

target_link_libraries(st_wren_host PRIVATE st_amiga_font)

if(BUILD_TESTING AND NOT WIN32 AND NOT CMAKE_CROSSCOMPILING
    AND Python3_Interpreter_FOUND AND ST_CONSOLE_TEST AND CMAKE_PROJECT_NAME STREQUAL "SyncTERM")
	foreach(_st_dos_case contracts panels directory forms keyboard names dropdowns switching failures creation connected safe offer)
		add_test(NAME syncterm_dos_${_st_dos_case}
			COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/src/tests/st_dos_ui_test.py
				$<TARGET_FILE:syncterm_app> ${_st_dos_case}
				--reports ${PROJECT_BINARY_DIR}/reports/dos-ui)
		set_tests_properties(syncterm_dos_${_st_dos_case} PROPERTIES TIMEOUT 120)
	endforeach()
endif()
