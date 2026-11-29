# Stand-in package for the existing macOS CI driver fixtures.
cmake_minimum_required(VERSION 3.22)
project(CIDosboxFixture NONE)
file(WRITE "${CMAKE_BINARY_DIR}/prefix.txt" "${CMAKE_BINARY_DIR}/package")
