cmake_minimum_required(VERSION 3.20)
project(huff VERSION 0.1.0 DESCRIPTION "Canonical length-limited Huffman reference codec" LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

if(PROJECT_IS_TOP_LEVEL)
  set(_huff_tests_default ON)
else()
  set(_huff_tests_default OFF)
endif()
option(HUFF_BUILD_TESTS "Build unit tests and register the golden-vector test" ${_huff_tests_default})
option(HUFF_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(HUFF_ENABLE_ASAN_UBSAN "Build with AddressSanitizer + UndefinedBehaviorSanitizer" OFF)

# ---- warnings / sanitizers (applied to our targets only, not to Catch2) -----
add_library(huff_options INTERFACE)
if(MSVC)
  target_compile_options(huff_options INTERFACE /W4)
  if(HUFF_WARNINGS_AS_ERRORS)
    target_compile_options(huff_options INTERFACE /WX)
  endif()
else()
  target_compile_options(huff_options INTERFACE -Wall -Wextra)
  if(HUFF_WARNINGS_AS_ERRORS)
    target_compile_options(huff_options INTERFACE -Werror)
  endif()
  if(HUFF_ENABLE_ASAN_UBSAN)
    target_compile_options(huff_options INTERFACE
      -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer -g)
    target_link_options(huff_options INTERFACE -fsanitize=address,undefined)
  endif()
endif()

# ---- codec library ----------------------------------------------------------
# HuffmanCompressor/include/huff/{codec,integrity}.hpp, HuffmanCompressor/src/*.cpp
# (A future frame/packing module (P4) adds frame.hpp / frame.cpp here.)
add_library(huff_codec STATIC
  HuffmanCompressor/src/codec.cpp
  HuffmanCompressor/src/integrity.cpp)
add_library(huff::codec ALIAS huff_codec)
target_include_directories(huff_codec PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/HuffmanCompressor/include>)
target_link_libraries(huff_codec PRIVATE huff_options)

# ---- CLI --------------------------------------------------------------------
add_executable(huff HuffmanCompressor/src/main.cpp)
target_compile_definitions(huff PRIVATE HUFF_USE_LIBRARY=1)  # link huff_codec, no amalgamation
target_link_libraries(huff PRIVATE huff_codec huff_options)

# ---- tests ------------------------------------------------------------------
if(HUFF_BUILD_TESTS)
  enable_testing()

  include(FetchContent)
  FetchContent_Declare(Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG        v3.7.1
    GIT_SHALLOW    TRUE)
  FetchContent_MakeAvailable(Catch2)
  list(APPEND CMAKE_MODULE_PATH ${catch2_SOURCE_DIR}/extras)
  include(Catch)

  add_executable(huff_tests tests/unit/test_codec.cpp)
  target_link_libraries(huff_tests PRIVATE huff_codec huff_options Catch2::Catch2WithMain)
  catch_discover_tests(huff_tests)

  # Golden vectors: file + stdin modes against the built CLI.
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  add_test(NAME huff_golden_vectors
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/golden/run_golden.py
            --bin $<TARGET_FILE:huff>)
  set_tests_properties(huff_golden_vectors PROPERTIES TIMEOUT 300)
endif()
