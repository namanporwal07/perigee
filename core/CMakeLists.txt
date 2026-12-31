cmake_minimum_required(VERSION 3.20)
project(perigee LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(PERIGEE_SANITIZE "Build with address and undefined-behaviour sanitizers" OFF)

add_library(perigee_core STATIC
  src/breakup.cpp
  src/conjunction.cpp
  src/debris.cpp
  src/drag.cpp
  src/elements.cpp
  src/frames.cpp
  src/hermite.cpp
  src/orbit_fit.cpp
  src/passes.cpp
  src/sgp4.cpp
  src/sun.cpp
  src/synthetic.cpp
  src/time.cpp)
target_include_directories(perigee_core PUBLIC include)
target_compile_options(perigee_core PRIVATE -Wall -Wextra -Wpedantic -Wshadow -O3)

if(EMSCRIPTEN)
  add_executable(perigee_wasm wasm/bindings.cpp)
  target_compile_options(perigee_core PUBLIC -msimd128 -fno-exceptions)
  target_link_libraries(perigee_wasm PRIVATE perigee_core)
  set_target_properties(perigee_wasm PROPERTIES OUTPUT_NAME perigee SUFFIX .mjs)
  target_link_options(perigee_wasm PRIVATE
    -O3 -lembind
    -sMODULARIZE=1 -sEXPORT_ES6=1 -sENVIRONMENT=web,worker,node
    -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=64MB -sSTACK_SIZE=1MB
    -sFILESYSTEM=0
    --emit-tsd perigee.d.ts)
  return()
endif()

find_package(Threads REQUIRED)
target_sources(perigee_core PRIVATE src/conjunction_parallel.cpp)
target_link_libraries(perigee_core PUBLIC Threads::Threads)
if(PERIGEE_SANITIZE)
  target_compile_options(perigee_core PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
  target_link_options(perigee_core PUBLIC -fsanitize=address,undefined)
endif()

add_executable(perigee cli/main.cpp)
target_link_libraries(perigee PRIVATE perigee_core)

include(FetchContent)
FetchContent_Declare(doctest
  URL https://github.com/doctest/doctest/archive/refs/tags/v2.4.11.tar.gz
  URL_HASH SHA256=632ed2c05a7f53fa961381497bf8069093f0d6628c5f26286161fbd32a560186
  SOURCE_SUBDIR none)  # header only, so its own build is not needed
FetchContent_MakeAvailable(doctest)

enable_testing()
add_executable(perigee_tests
  tests/main.cpp
  tests/test_breakup.cpp
  tests/test_conjunction.cpp
  tests/test_elements.cpp
  tests/test_frames.cpp
  tests/test_passes.cpp
  tests/test_sgp4.cpp)
target_include_directories(perigee_tests PRIVATE ${doctest_SOURCE_DIR}/doctest)
target_compile_definitions(perigee_tests PRIVATE TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
target_link_libraries(perigee_tests PRIVATE perigee_core)
add_test(NAME perigee_tests COMMAND perigee_tests)
