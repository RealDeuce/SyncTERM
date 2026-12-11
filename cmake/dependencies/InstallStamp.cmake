# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
# Include the installed file list so a partial cache restore is a miss, even
# when it contains the completion stamp and the primary library.
function(syncterm_dependency_install_stamp out prefix key)
	file(GLOB_RECURSE files RELATIVE "${prefix}" "${prefix}/*")
	list(REMOVE_ITEM files syncterm-install.key)
	string(SHA256 stamp "${key};${files}")
	set(${out} "${stamp}" PARENT_SCOPE)
endfunction()
