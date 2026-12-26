# Copyright (c) 2026 Stephen Hurd
# SPDX-License-Identifier: BSD-2-Clause
include_guard(DIRECTORY)
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

option(SYNCTERM_INSTALL_LIBRARIES "Install the static library development packages" OFF)

# The two packages ship together. Bump for any incompatible change, including
# changes to support archives shared between them.
set(ST_PACKAGE_VERSION 0.1.0)

# All source and generated include directories belong to the producer.
# Only the entry target advertises the curated installed header directory.
function(st_package_build_paths target property)
	get_property(paths TARGET ${target} PROPERTY ${property})
	if(paths)
		set_property(TARGET ${target} PROPERTY ${property} "$<BUILD_INTERFACE:${paths}>")
	endif()
endfunction()

function(st_install_package package entry)
	cmake_parse_arguments(PARSE_ARGV 2 pkg "" "REQUIRES" "TARGETS;HEADERS;NOTICES")
	set(directory "${CMAKE_INSTALL_LIBDIR}/cmake/${package}")
	set(headers "${CMAKE_INSTALL_INCLUDEDIR}/${package}")

	# Follow the actual static link interface, including CMake's LINK_ONLY
	# edges for PRIVATE dependencies. Shared targets belong to the first
	# export (STConsole), which STCTerm imports before loading its own targets.
	set(pending ${entry} ${pkg_TARGETS})
	set(targets)
	set(dependencies)
	set(external)
	while(pending)
		list(POP_FRONT pending target)
		get_property(owner TARGET ${target} PROPERTY ST_PACKAGE)
		if(owner)
			continue()
		endif()
		set_property(TARGET ${target} PROPERTY ST_PACKAGE "${package}")
		list(APPEND targets ${target})
		foreach(property INTERFACE_INCLUDE_DIRECTORIES INTERFACE_SYSTEM_INCLUDE_DIRECTORIES
				INTERFACE_LINK_DIRECTORIES)
			st_package_build_paths(${target} ${property})
		endforeach()
		get_property(links TARGET ${target} PROPERTY INTERFACE_LINK_LIBRARIES)
		set(interface)
		foreach(link IN LISTS links)
			set(item "${link}")
			set(path "")
			if(link MATCHES "^[$]<(LINK_ONLY|[$]<CONFIG:[^>]+>):(.*)>$")
				set(item "${CMAKE_MATCH_2}")
			endif()
			if(item MATCHES "^(Threads|Intl)::")
				list(APPEND dependencies "${CMAKE_MATCH_1}")
			elseif(TARGET "${item}")
				get_property(mode TARGET ${item} PROPERTY ST_DEP_LINKAGE)
				get_property(imported TARGET ${item} PROPERTY IMPORTED)
				if(mode STREQUAL "RUNTIME")
					list(APPEND interface "$<BUILD_INTERFACE:${link}>")
					continue()
				elseif(imported)
					get_property(path TARGET ${item} PROPERTY IMPORTED_IMPLIB)
					if(NOT path)
						get_property(path TARGET ${item} PROPERTY IMPORTED_LOCATION)
					endif()
				else()
					list(APPEND pending "${item}")
				endif()
			elseif(IS_ABSOLUTE "${item}")
				set(path "${item}")
			endif()
			if(path)
				# Linked SDKs stay external. Rediscover the selected archive or
				# shared library in the consumer's SDK, preserving its suffix.
				get_filename_component(filename "${path}" NAME)
				string(MAKE_C_IDENTIFIER "${filename}" id)
				set(name "${package}::external_${id}")
				list(APPEND external "${filename}")
				string(REPLACE "${item}" "${name}" installed "${link}")
				list(APPEND interface "$<BUILD_INTERFACE:${link}>" "$<INSTALL_INTERFACE:${installed}>")
			else()
				list(APPEND interface "${link}")
			endif()
		endforeach()
		set_property(TARGET ${target} PROPERTY INTERFACE_LINK_LIBRARIES "${interface}")
	endwhile()
	target_include_directories(${entry} INTERFACE "$<INSTALL_INTERFACE:${headers}>")
	list(REMOVE_DUPLICATES dependencies)
	list(REMOVE_DUPLICATES external)
	install(TARGETS ${targets} EXPORT ${package}Targets
		ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}" COMPONENT Development)
	install(EXPORT ${package}Targets NAMESPACE ${package}::
		DESTINATION "${directory}" COMPONENT Development)
	install(FILES ${pkg_HEADERS} DESTINATION "${headers}" COMPONENT Development)
	install(FILES ${pkg_NOTICES} DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/${package}"
		COMPONENT Development)
	set(prerequisite "")
	if(pkg_REQUIRES)
		set(prerequisite "find_dependency(${pkg_REQUIRES} ${ST_PACKAGE_VERSION} EXACT CONFIG)")
	endif()
	configure_package_config_file("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/STPackageConfig.cmake.in"
		"${CMAKE_CURRENT_BINARY_DIR}/${package}Config.cmake" INSTALL_DESTINATION "${directory}")
	write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/${package}ConfigVersion.cmake"
		VERSION "${ST_PACKAGE_VERSION}" COMPATIBILITY ExactVersion)
	install(FILES "${CMAKE_CURRENT_BINARY_DIR}/${package}Config.cmake"
		"${CMAKE_CURRENT_BINARY_DIR}/${package}ConfigVersion.cmake"
		DESTINATION "${directory}" COMPONENT Development)
endfunction()
