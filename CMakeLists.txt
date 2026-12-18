cmake_minimum_required(VERSION 3.28)

project(herald_core
  VERSION 0.1.0
  DESCRIPTION "Herald core: pure C++17 messenger core shared by all Herald builds"
  LANGUAGES CXX)

# Pure C++17, no platform dependencies, no compiler extensions.
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Third-party dependencies (FetchContent, exact tags) are included before the
# warning flags below so their targets never inherit our -Werror flags.
include(cmake/Dependencies.cmake)

# Warnings are errors on every compiler.
if(MSVC)
  add_compile_options(/W4 /WX)
else()
  add_compile_options(-Wall -Wextra -Wpedantic -Werror)
endif()

# The core library: pure value types and pure functions only (design spec 4.2).
# src/herald.cpp anchors the static library; real units land in src/ with their
# public headers in include/herald/.
add_library(herald_core STATIC src/herald.cpp src/envelope.cpp src/messages.cpp
                           src/sync.cpp src/call_state_machine.cpp
                           src/file_transfer.cpp src/sha256.cpp)
target_include_directories(herald_core
  PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
# Envelope headers expose nlohmann/json, so propagate it to every consumer.
target_link_libraries(herald_core PUBLIC nlohmann_json::nlohmann_json)

enable_testing()
add_subdirectory(tests)
