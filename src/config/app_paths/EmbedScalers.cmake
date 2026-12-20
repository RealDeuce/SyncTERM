# SPDX-License-Identifier: BSD-2-Clause
# librashader opens presets by filename. Embed the small standalone pack
# so relocatable installations need no resource search path.
set(pack "${CMAKE_CURRENT_LIST_DIR}/../../../resources/scalers")
set(data "")
foreach(name crt-hyllian-fast.slang crt-lottes.slang lcd3x.slang color-mangler.slang
             crt-hyllian-fast.slangp crt-lottes.slangp lcd3x.slangp green.slangp amber.slangp)
	set(path "${pack}/${name}")
	set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
	string(MAKE_C_IDENTIFIER "${name}" symbol)
	string(APPEND data "static const unsigned char ${symbol}[] = {\n")
	file(SIZE "${path}" size)
	math(EXPR last "${size} - 1")
	foreach(offset RANGE 0 ${last} 256)
		file(READ "${path}" block OFFSET ${offset} LIMIT 256 HEX)
		string(REGEX REPLACE "(..)" "0x\\1," block "${block}")
		string(APPEND data "${block}\n")
	endforeach()
	string(APPEND data "};\n")
endforeach()
file(CONFIGURE OUTPUT embedded_scalers.h CONTENT "${data}" @ONLY)
