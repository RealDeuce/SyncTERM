# Build the pinned package with SyncTERM's target toolchain before its ABI probe.
cmake_minimum_required(VERSION 3.22)
project(SyncTERMLibdosboxPackage LANGUAGES C CXX)
include(ExternalProject)
if(POLICY CMP0135)
	cmake_policy(SET CMP0135 NEW)
endif()

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/dependencies/lock.json" lock)
foreach(field IN ITEMS version url sha256)
	string(JSON ${field} GET "${lock}" dependencies LIBDOSBOX ${field})
endforeach()
if(APPLE)
	# The Autotools core requires an explicit architecture even for a native slice.
	if(NOT CMAKE_OSX_ARCHITECTURES)
		set(CMAKE_OSX_ARCHITECTURES "${CMAKE_HOST_SYSTEM_PROCESSOR}")
	endif()
elseif(NOT WIN32)
	find_package(PkgConfig REQUIRED)
	unset(__pkg_config_checked_SDL2 CACHE)
	pkg_check_modules(SDL2 QUIET sdl2)
endif()
if(MINGW)
	configure_file(mingw-runtime.cmake.in mingw-runtime.cmake @ONLY)
endif()
file(SHA256 "${CMAKE_CURRENT_LIST_FILE}" recipe)
set(identity "${version};${sha256};${recipe};${CMAKE_CURRENT_BINARY_DIR}"
	"${CMAKE_SYSTEM_NAME};${CMAKE_SYSTEM_VERSION};${CMAKE_SYSTEM_PROCESSOR};${CMAKE_SIZEOF_VOID_P}"
	"${CMAKE_GENERATOR};${CMAKE_GENERATOR_PLATFORM};${CMAKE_GENERATOR_TOOLSET};${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}"
	"${CMAKE_C_COMPILER};${CMAKE_C_COMPILER_ID};${CMAKE_C_COMPILER_VERSION};${CMAKE_C_FLAGS}"
	"${CMAKE_CXX_COMPILER};${CMAKE_CXX_COMPILER_ID};${CMAKE_CXX_COMPILER_VERSION};${CMAKE_CXX_FLAGS}"
	"${CMAKE_OSX_ARCHITECTURES};${CMAKE_OSX_SYSROOT};${CMAKE_OSX_DEPLOYMENT_TARGET}"
	"$ENV{CPPFLAGS};$ENV{LDFLAGS};${SDL2_VERSION};${SDL2_CFLAGS};${SDL2_LDFLAGS}")
string(SHA256 digest "${identity}")
string(SUBSTRING "${digest}" 0 16 key)
set(prefix "${CMAKE_CURRENT_BINARY_DIR}/packages/${key}")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/prefix.txt" "${prefix}")
set(sdl_package "${prefix}/lib/cmake/SDL2")
if(EXISTS "${prefix}/complete" AND EXISTS "${prefix}/lib/cmake/libdosbox/libdosboxConfig.cmake"
	AND (SDL2_FOUND OR EXISTS "${sdl_package}/SDL2Config.cmake"))
	message(STATUS "Using cached libdosbox ${version} from ${prefix}")
	return()
endif()

set(work "${CMAKE_CURRENT_BINARY_DIR}/w/${key}")
set(source "${work}/src")
ExternalProject_Add(dosbox_source
	PREFIX "${work}/download" SOURCE_DIR "${source}"
	DOWNLOAD_DIR "${CMAKE_CURRENT_BINARY_DIR}/downloads"
	URL "${url}" URL_HASH "SHA256=${sha256}" TLS_VERIFY ON
	CONFIGURE_COMMAND "" BUILD_COMMAND "" INSTALL_COMMAND "")

set(options -DCMAKE_BUILD_TYPE=MinSizeRel "-DCMAKE_INSTALL_PREFIX=${prefix}" -DCMAKE_INSTALL_LIBDIR=lib
	"-DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}" "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}")
if(CMAKE_TOOLCHAIN_FILE)
	list(APPEND options "-DCMAKE_TOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE}" "-DCI_MINGW_BITS=${CI_MINGW_BITS}")
endif()
set(prerequisite dosbox_source)
if(APPLE)
	list(APPEND options "-DCMAKE_OSX_SYSROOT=${CMAKE_OSX_SYSROOT}"
		"-DCMAKE_OSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}")
	string(REPLACE ";" "|" sdl_archs "${CMAKE_OSX_ARCHITECTURES}")
	set(sdl_arch_option "-DCMAKE_OSX_ARCHITECTURES=${sdl_archs}")
endif()
if(APPLE OR WIN32 OR NOT SDL2_FOUND)
	# Static SDL2 also keeps the DOS-enabled distribution independent of a
	# runner-local SDL2 DLL or shared object.
	ExternalProject_Add(dosbox_sdl DEPENDS dosbox_source
		PREFIX "${work}/s" SOURCE_DIR "${source}/vs/sdl2" DOWNLOAD_COMMAND ""
		LIST_SEPARATOR "|"
		CMAKE_ARGS ${options} ${sdl_arch_option} -DSDL_INSTALL_CMAKEDIR=lib/cmake/SDL2
			-DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST=OFF -DCMAKE_POSITION_INDEPENDENT_CODE=ON)
	set(prerequisite dosbox_sdl)
	if(WIN32)
		list(APPEND options "-DSDL2_DIR=${sdl_package}")
	elseif(NOT APPLE)
		# SDL_syswm.h includes Xlib when the vendored SDL2 enables X11.
		# Its pkg-config file only advertises the SDL2 include directories.
		find_package(X11 QUIET)
		if(X11_FOUND)
			set(includes ${X11_INCLUDE_DIR})
			if(NOT "$ENV{CPATH}" STREQUAL "")
				list(APPEND includes "$ENV{CPATH}")
			endif()
			list(JOIN includes ":" includes)
			set(core_build BUILD_COMMAND "${CMAKE_COMMAND}" -E env "CPATH=${includes}"
				"${CMAKE_COMMAND}" --build <BINARY_DIR> --config MinSizeRel)
		endif()
	endif()
endif()
set(core_options ${options} -DBUILD_TESTING=OFF "-DLIBDOSBOX_SOURCE_RELEASE=${version}"
	"-DLIBDOSBOX_BUILD_JOBS=$ENV{CMAKE_BUILD_PARALLEL_LEVEL}")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	# libdosbox partially links its ELF objects, then makes their C++ symbols
	# local. Dissolve COMDAT groups at that link so the application's linker
	# cannot discard a section still referenced by a private symbol.
	include(CheckLinkerFlag)
	check_linker_flag(CXX "LINKER:--force-group-allocation" dosbox_force_groups)
	if(dosbox_force_groups)
		# objcopy can localize weak inline statics, but leaves GNU-unique
		# ones visible to consumers after their COMDAT groups are gone.
		# The producer uses CXXFLAGS, but omits LDFLAGS for its partial link.
		list(APPEND core_options "-DCMAKE_CXX_FLAGS=${CMAKE_CXX_FLAGS} -fno-gnu-unique -Wl,--force-group-allocation")
	endif()
endif()
list(LENGTH CMAKE_OSX_ARCHITECTURES arch_count)
if(APPLE AND arch_count GREATER 1)
	# Stage the two thin installs in the layout expected by the pinned
	# producer's universal packaging script. SDL2 already contains both slices.
	foreach(arch IN LISTS CMAKE_OSX_ARCHITECTURES)
		string(REPLACE "_" "-" job_arch "${arch}")
		set(stage "${work}/build-output/ci/macos-${job_arch}/install")
		ExternalProject_Add(dosbox_${arch} DEPENDS ${prerequisite}
			PREFIX "${work}/${arch}" SOURCE_DIR "${source}" DOWNLOAD_COMMAND ""
			CMAKE_ARGS ${core_options} "-DCMAKE_OSX_ARCHITECTURES=${arch}"
			INSTALL_COMMAND "${CMAKE_COMMAND}" --install <BINARY_DIR> --config MinSizeRel --prefix "${stage}")
		list(APPEND slices dosbox_${arch})
	endforeach()
	add_custom_target(libdosbox ALL
		COMMAND sh "${source}/ci/macos-universal.sh"
		COMMAND "${CMAKE_COMMAND}" -E copy_directory "${work}/build-output/ci/macos-universal/install" "${prefix}"
		COMMAND "${CMAKE_COMMAND}" -E touch "${prefix}/complete"
		WORKING_DIRECTORY "${work}" DEPENDS ${slices} VERBATIM)
else()
	if(APPLE)
		list(APPEND core_options "-DCMAKE_OSX_ARCHITECTURES=${CMAKE_OSX_ARCHITECTURES}")
	endif()
	ExternalProject_Add(libdosbox DEPENDS ${prerequisite}
		PREFIX "${work}/d" SOURCE_DIR "${source}" DOWNLOAD_COMMAND ""
		CMAKE_ARGS ${core_options} ${core_build}
		INSTALL_COMMAND "${CMAKE_COMMAND}" --install <BINARY_DIR> --config MinSizeRel
			COMMAND "${CMAKE_COMMAND}" -E touch "${prefix}/complete")
endif()
