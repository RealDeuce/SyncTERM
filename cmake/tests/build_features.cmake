# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
file(READ "${BUILD_DIR}/syncterm-configuration.txt" report)
file(STRINGS "${BUILD_DIR}/syncterm-generated/st_build_options.inc" rows
	REGEX "^ST_BUILD_OPTION")
list(LENGTH rows count)
set(expected_count 57)
if(NOT count EQUAL expected_count)
	message(FATAL_ERROR "Expected ${expected_count} Build Options entries, found ${count}")
endif()
foreach(item "Unifont (SyncTERM Unicode)" UNSCII "Noto Emoji" "Noto Color Emoji"
	"DeuceSSH (SSH)" "OpenSSL (TLS, symmetric ciphers)" "Botan 3 (TLS, symmetric ciphers)"
	"System password storage" "Encrypted BBS lists" "Operation Overkill ][ Terminal" "JPEG XL support"
	SDL "X11 Support" Xinerama XRandR XRender "OpenGL scaling" "Slang presets (librashader)" GDI Wayland Quartz "Win32 Console"
	ncurses ANSI libretro "Testing bitmap backend" OSS ALSA WASAPI PortAudio
	PipeWire PulseAudio "Core Audio" libsndfile WinMM "Apple DLS" "ALSA Sequencer"
	FluidSynth libADLMIDI
	"DOS emulator (static libdosbox)" "D-Modem (SIP)"
	"MOD and S3M (libopenmpt)"
	"GLX"
	"Wayland EGL (EGL and wayland-egl)"
	"Wayland system cursors" "Wayland cursor themes (libwayland-cursor)"
	"Wayland keyboard (xkbcommon)"
	"ANSI terminfo"
	"XInput" "HIDAPI"
	"libusb"
	"Kernel controllers (libudev and libevdev)")
	string(FIND "${report}" "${item}" present)
	if(present EQUAL -1)
		message(FATAL_ERROR "Configuration report omitted ${item}")
	endif()
endforeach()
if(NOT rows MATCHES [=[ST_BUILD_OPTION\("Archives", "libzip( \((runtime loaded|static|shared)\))?", (true|false)\)]=])
	message(FATAL_ERROR "Build Options omitted the libzip archive capability")
endif()
foreach(row IN LISTS rows)
	if(NOT row MATCHES [=[^ST_BUILD_OPTION\("([^"]+)", "([^"]+)", (.+)\)$]=])
		message(FATAL_ERROR "Invalid generated Build Options row: ${row}")
	endif()
	string(FIND "${report}" "  ${CMAKE_MATCH_2}: " present)
	if(present EQUAL -1)
		message(FATAL_ERROR "Generated application row missing from report: ${row}")
	endif()
endforeach()
