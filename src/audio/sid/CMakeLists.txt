add_library(st_sid STATIC st_sid.c)
target_include_directories(st_sid PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
set_target_properties(st_sid PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
syncterm_dependency_math(st_sid)
