# Build the pinned native CI package before SyncTERM probes its static ABI.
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
find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED sdl2)
file(SHA256 "${CMAKE_CURRENT_LIST_FILE}" recipe)
string(SHA256 key "${version};${sha256};${recipe};${CMAKE_SYSTEM_NAME};${CMAKE_SYSTEM_VERSION};${CMAKE_SYSTEM_PROCESSOR};${CMAKE_C_COMPILER};${CMAKE_C_COMPILER_ID};${CMAKE_C_COMPILER_VERSION};${CMAKE_C_FLAGS};${CMAKE_CXX_COMPILER};${CMAKE_CXX_COMPILER_ID};${CMAKE_CXX_COMPILER_VERSION};${CMAKE_CXX_FLAGS};$ENV{CPPFLAGS};$ENV{LDFLAGS};${SDL2_VERSION};${SDL2_CFLAGS};${SDL2_LDFLAGS}")
set(prefix "${CMAKE_CURRENT_BINARY_DIR}/packages/${key}")
set(package "${prefix}/lib/cmake/libdosbox")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/package-dir.txt" "${package}")
if(EXISTS "${prefix}/complete" AND EXISTS "${package}/libdosboxConfig.cmake")
	message(STATUS "Using cached libdosbox ${version} from ${prefix}")
	return()
endif()

ExternalProject_Add(libdosbox
	PREFIX "${CMAKE_CURRENT_BINARY_DIR}/work/${key}"
	URL "${url}" URL_HASH "SHA256=${sha256}" TLS_VERIFY ON
	CMAKE_ARGS -DBUILD_TESTING=OFF -DCMAKE_BUILD_TYPE=MinSizeRel
		"-DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}" "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
		"-DCMAKE_INSTALL_PREFIX=${prefix}" -DCMAKE_INSTALL_LIBDIR=lib
		"-DLIBDOSBOX_SOURCE_RELEASE=${version}" "-DLIBDOSBOX_BUILD_JOBS=$ENV{CMAKE_BUILD_PARALLEL_LEVEL}"
	BUILD_ALWAYS TRUE
	INSTALL_COMMAND "${CMAKE_COMMAND}" --install <BINARY_DIR> --config MinSizeRel
		COMMAND "${CMAKE_COMMAND}" -E touch "${prefix}/complete")
