# Link+ for VirtualDJ: a VirtualDJ 8 sound effect for use with Ableton Link.
# Builds on its own: dev\fetch.ps1 (tools, Ableton Link, the VirtualDJ 8 SDK),
# then dev\build.ps1. Output: build\bin\Link+.dll and the tests.
cmake_minimum_required(VERSION 3.20)
project(link_plus LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

# Neither is kept in git; dev\fetch.ps1 puts them here.
set(VDJSDK_DIR "${CMAKE_SOURCE_DIR}/third_party/downloads/vdjsdk" CACHE PATH "VirtualDJ 8 plugin SDK headers")
set(LINK_DIR "${CMAKE_SOURCE_DIR}/third_party/downloads/link" CACHE PATH "Ableton Link")
if(NOT EXISTS "${VDJSDK_DIR}/vdjDsp8.h")
  message(FATAL_ERROR "The VirtualDJ 8 SDK is not in ${VDJSDK_DIR}. Run dev\\fetch.ps1 first.")
endif()
if(NOT EXISTS "${LINK_DIR}/include/ableton/Link.hpp")
  message(FATAL_ERROR "Ableton Link is not in ${LINK_DIR}. Run dev\\fetch.ps1 first.")
endif()

add_compile_definitions(UNICODE _UNICODE NOMINMAX _WIN32_WINNT=0x0A00)
add_compile_options(-Wall -Wno-unknown-pragmas -Wno-missing-braces)
# Everything static: the plugin runs inside VirtualDJ and must not need any DLL
# of ours or of the compiler's (the tests check its imports).
add_link_options(-static)

# Ableton Link, with its asio module. With MinGW, asio must be told it has
# threads (ASIO_HAS_THREADS=1), otherwise it uses no-op threads and Link never runs.
set(LINK_INCLUDES ${LINK_DIR}/include ${LINK_DIR}/modules/asio-standalone/include)
set(LINK_DEFINES LINK_PLATFORM_WINDOWS=1 ASIO_STANDALONE ASIO_HAS_THREADS=1)
set(LINK_LIBS ws2_32 iphlpapi winmm mswsock)
# Warnings from Ableton Link's own headers (ScanIpIfAddrs.hpp: an unused field).
set(LINK_QUIET -Wno-unused-parameter -Wno-deprecated-declarations -Wno-unused-private-field)

# The plugin. VirtualDJ lists a plugin by its file name: Link+.dll shows as "Link+".
add_library(linkplus SHARED src/linkplus.cpp src/linkplus.def)
set_target_properties(linkplus PROPERTIES PREFIX "" OUTPUT_NAME "Link+")
target_include_directories(linkplus PRIVATE ${VDJSDK_DIR} ${LINK_INCLUDES})
target_compile_definitions(linkplus PRIVATE ${LINK_DEFINES})
target_compile_options(linkplus PRIVATE ${LINK_QUIET} -Wno-ignored-attributes -Wno-invalid-offsetof)
target_link_libraries(linkplus PRIVATE ${LINK_LIBS})

# The tests: the tempo maths, and the built plugin (its name, what it imports).
# They load the plugin but never start it: no Ableton Link, no network.
add_executable(linkplus_tests tests/unit_tests.cpp)
target_include_directories(linkplus_tests PRIVATE src)
add_dependencies(linkplus_tests linkplus)

# linkprobe: one Ableton Link peer, for trying Link+ by hand (prints peers and
# tempo; --set 125 changes the session's tempo).
add_executable(linkprobe tools/linkprobe.cpp)
target_include_directories(linkprobe PRIVATE ${LINK_INCLUDES})
target_compile_definitions(linkprobe PRIVATE ${LINK_DEFINES})
target_compile_options(linkprobe PRIVATE ${LINK_QUIET})
target_link_libraries(linkprobe PRIVATE ${LINK_LIBS})
