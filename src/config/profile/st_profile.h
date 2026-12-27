/* SyncTERM connection profile model. */

/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#ifndef ST_PROFILE_H_
#define ST_PROFILE_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "st_codepage.h"

#define ST_PROFILE_NAME_SCALAR_MAX      30
#define ST_PROFILE_NAME_MAX             (ST_PROFILE_NAME_SCALAR_MAX * 2)
#define ST_PROFILE_ADDRESS_MAX          64
#define ST_PROFILE_USER_MAX             30
#define ST_PROFILE_PASSWORD_MAX         128
#define ST_PROFILE_SYSTEM_PASSWORD_MAX  128
#define ST_PROFILE_FONT_MAX             100
#define ST_PROFILE_GHOST_PROGRAM_MAX    8
#define ST_PROFILE_DMODEM_INIT_MAX      63
#define ST_PROFILE_COMMENT_MAX          1023
#define ST_PROFILE_WREN_SCRIPTS_MAX     1023
#define ST_PROFILE_TLS_PSK_IDENTITY_MAX 128
#define ST_PROFILE_TLS_PSK_MAX          256
#define ST_PROFILE_TERMINAL_NAME_MAX    31
#define ST_PROFILE_WEBSOCKET_TARGET_MAX 2048

enum st_profile_source {
	ST_PROFILE_SOURCE_USER,
	ST_PROFILE_SOURCE_SYSTEM,
};

enum st_connection_type {
	ST_CONNECTION_UNKNOWN,
	ST_CONNECTION_RLOGIN,
	ST_CONNECTION_RLOGIN_REVERSED,
	ST_CONNECTION_TELNET,
	ST_CONNECTION_RAW,
	ST_CONNECTION_SSH,
	ST_CONNECTION_SSH_NO_AUTH,
	ST_CONNECTION_MODEM,
	ST_CONNECTION_SERIAL,
	ST_CONNECTION_SERIAL_3WIRE,
	ST_CONNECTION_SHELL,
	ST_CONNECTION_MBBS_GHOST,
	ST_CONNECTION_TELNET_TLS,
	ST_CONNECTION_MQTT,
	ST_CONNECTION_TELNET_WS,
	ST_CONNECTION_TELNET_WSS,
	ST_CONNECTION_DMODEM,
};

enum st_voipms_route {
	ST_VOIPMS_ROUTE_DEFAULT,
	ST_VOIPMS_ROUTE_PREMIUM,
	ST_VOIPMS_ROUTE_VALUE,
};

enum st_screen_mode {
	ST_SCREEN_MODE_CURRENT,
	ST_SCREEN_MODE_80X25,
	ST_SCREEN_MODE_LCD_80X25,
	ST_SCREEN_MODE_80X28,
	ST_SCREEN_MODE_80X30,
	ST_SCREEN_MODE_80X43,
	ST_SCREEN_MODE_80X50,
	ST_SCREEN_MODE_80X60,
	ST_SCREEN_MODE_132X37,
	ST_SCREEN_MODE_132X52,
	ST_SCREEN_MODE_132X25,
	ST_SCREEN_MODE_132X28,
	ST_SCREEN_MODE_132X30,
	ST_SCREEN_MODE_132X34,
	ST_SCREEN_MODE_132X43,
	ST_SCREEN_MODE_132X50,
	ST_SCREEN_MODE_132X60,
	ST_SCREEN_MODE_C64,
	ST_SCREEN_MODE_C128_40,
	ST_SCREEN_MODE_C128_80,
	ST_SCREEN_MODE_ATARI,
	ST_SCREEN_MODE_ATARI_XEP80,
	ST_SCREEN_MODE_CUSTOM,
	ST_SCREEN_MODE_EGA_80X25,
	ST_SCREEN_MODE_VGA_80X25,
	ST_SCREEN_MODE_PRESTEL,
	ST_SCREEN_MODE_BEEB,
	ST_SCREEN_MODE_ATARIST_40X25,
	ST_SCREEN_MODE_ATARIST_80X25,
	ST_SCREEN_MODE_ATARIST_80X25_MONO,
	ST_SCREEN_MODE_AMIGA_640X200,
	ST_SCREEN_MODE_AMIGA_640X400,
	ST_SCREEN_MODE_CGA_80X25,
	ST_SCREEN_MODE_PROTERM_IIC,
	ST_SCREEN_MODE_PROTERM_IIGS,
	ST_SCREEN_MODE_VIC20,
	ST_SCREEN_MODE_COUNT,
};

enum st_address_family {
	ST_ADDRESS_FAMILY_UNSPECIFIED,
	ST_ADDRESS_FAMILY_IPV4,
	ST_ADDRESS_FAMILY_IPV6,
	ST_ADDRESS_FAMILY_HAPPY_EYEBALLS,
};

enum st_graphics_mode {
	ST_GRAPHICS_NONE,
	ST_GRAPHICS_RIP_1,
	ST_GRAPHICS_RIP_3,
	ST_GRAPHICS_SKYPIX_13,
	ST_GRAPHICS_SKYPIX_31,
	ST_GRAPHICS_IGS_221,
	ST_GRAPHICS_BIG_103,
	ST_GRAPHICS_DDOFX_20,
	ST_GRAPHICS_TURBO56K,
};

enum st_door_detection {
	ST_DOOR_DETECT_OOII = 1 << 0,
	ST_DOOR_DETECT_PIT  = 1 << 1,
	ST_DOOR_DETECT_MK   = 1 << 2,
	ST_DOOR_DETECT_LOD  = 1 << 3,
	ST_DOOR_DETECT_ALL  = ST_DOOR_DETECT_OOII | ST_DOOR_DETECT_PIT | ST_DOOR_DETECT_MK | ST_DOOR_DETECT_LOD,
};

enum st_profile_parity {
	ST_PROFILE_PARITY_NONE,
	ST_PROFILE_PARITY_EVEN,
	ST_PROFILE_PARITY_ODD,
};

enum st_profile_flow_control {
	ST_PROFILE_FLOW_RTS_CTS,
	ST_PROFILE_FLOW_XON_XOFF,
	ST_PROFILE_FLOW_RTS_CTS_XON_XOFF,
	ST_PROFILE_FLOW_NONE,
};

enum st_profile_log_level {
	ST_PROFILE_LOG_EMERGENCY,
	ST_PROFILE_LOG_ALERT,
	ST_PROFILE_LOG_CRITICAL,
	ST_PROFILE_LOG_ERROR,
	ST_PROFILE_LOG_WARNING,
	ST_PROFILE_LOG_NOTICE,
	ST_PROFILE_LOG_INFO,
	ST_PROFILE_LOG_DEBUG,
};

enum st_profile_music {
	ST_PROFILE_MUSIC_SYNCTERM,
	ST_PROFILE_MUSIC_BANSI,
	ST_PROFILE_MUSIC_ALL,
};

/* Other encoding values are canonical enum st_codepage values. */
enum {
	ST_PROFILE_ENCODING_UTF8 = 255
};

bool        st_profile_encoding_valid(int encoding);
int         st_profile_encoding_canonical(int encoding);
const char *st_profile_encoding_name(int encoding);
bool        st_profile_encoding_parse(const char *name, int *encoding);

enum st_tls_version {
	ST_TLS_VERSION_UNKNOWN,
	ST_TLS_VERSION_1_2,
	ST_TLS_VERSION_1_3,
};

/* Zero columns denotes an inherited Custom mode in a BBS profile. */
struct st_custom_screen_mode {
	int columns;
	int rows;
	int font_height;
	int aspect_width;
	int aspect_height;
};

/* Decode a directory/Wren tuple. Leave result unchanged on invalid input. */
bool st_profile_custom_screen_mode(struct st_custom_screen_mode *result, const int64_t values[5]);

struct st_profile {
	/* These path fields are owned; NULL represents an absent path. */
	char    *password_ref;
	char    *system_password_ref;
	char    *download_directory;
	char    *upload_directory;
	char    *log_path;
	char    *tls_trusted_certificate;
	char    *tls_client_certificate;
	char    *tls_client_key;
	time_t   added;
	time_t   connected;
	uint32_t palette[16];
	uint32_t calls;
	uint32_t bps_rate;
	int32_t  sort_order;
	int      connection_type;
	int      source;
	int      identifier;
	int      screen_mode;
	struct st_custom_screen_mode custom_screen_mode;
	int      encoding;
	int      transfer_log_level;
	int      protocol_log_level;
	int      cterm_log_level;
	int      music;
	int      address_family;
	int      voipms_route;
	int      graphics_mode;
	unsigned disabled_door_detection;
	uint16_t amiga_font_size;
	char     amiga_font[256];
	int      flow_control;
	int      tls_psk_version;
	int      tls_version_floor;
	int      parity;
	unsigned palette_size;
	uint16_t port;
	uint16_t stop_bits;
	uint16_t data_bits;
	char     name[ST_PROFILE_NAME_MAX + 1];
	char     address[ST_PROFILE_ADDRESS_MAX + 1];
	char                         websocket_target[ST_PROFILE_WEBSOCKET_TARGET_MAX + 1];
	char     username[ST_PROFILE_USER_MAX + 1];
	char     password[ST_PROFILE_PASSWORD_MAX + 1];
	char     system_password[ST_PROFILE_SYSTEM_PASSWORD_MAX + 1];
	char     font[ST_PROFILE_FONT_MAX + 1];
	char     dmodem_init[ST_PROFILE_DMODEM_INIT_MAX + 1];
	char     ghost_program[ST_PROFILE_GHOST_PROGRAM_MAX + 1];
	char     comment[ST_PROFILE_COMMENT_MAX + 1];
	char     wren_scripts[ST_PROFILE_WREN_SCRIPTS_MAX + 1];
	char     tls_psk_identity[ST_PROFILE_TLS_PSK_IDENTITY_MAX + 1];
	char     tls_psk[ST_PROFILE_TLS_PSK_MAX + 1];
	char     terminal_name[ST_PROFILE_TERMINAL_NAME_MAX + 1];
	uint8_t  ssh_fingerprint[32];
	uint8_t  ssh_fingerprint_size;
	bool     hide_status;
	bool     append_log;
	bool     hide_popups;
	bool     no_aspect_correction;
	bool     force_lcf;
	bool     yellow_is_yellow;
	bool     sftp_public_key;
	bool     ssh_allow_aes128_cbc;
	bool     ssh_accept_early_data;
	bool     telnet_no_binary;
	bool     telnet_force_binary;
	bool     defer_telnet_negotiation;
	bool     local_echo;
	bool     tls_trust_web_pki;
	bool     expand_lf;
	uint8_t commodore_background; /* PETSCII background palette index, 0..15. */
	bool proterm_destructive_backspace;
	bool auto_detect_multi_punter;
};

/* ProTERM fixes the character set to the selected machine. */
int st_profile_effective_encoding(const struct st_profile *profile);

/* Returns zero for connection types without an inherent network port. */
uint16_t st_connection_default_port(enum st_connection_type type);
void     st_profile_init(struct st_profile *profile);
void     st_profile_dispose(struct st_profile *profile);
/* Result must previously have been initialized; it is replaced on success. */
bool st_profile_copy(struct st_profile *result, const struct st_profile *source);

const char *st_profile_ghost_program(const struct st_profile *profile);
bool        st_profile_script_name_valid(const char *name, size_t length);
/* Append one name to a canonical comma list, retaining first occurrence order.
 * Failure leaves the list unchanged. */
bool st_profile_scripts_append(char *scripts, const char *name, size_t length);
/* ASCII whitespace is trimmed per item. Invalid input leaves result unchanged. */
bool st_profile_scripts_parse(char *result, const char *input);

#endif
