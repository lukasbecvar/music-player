cmake_minimum_required(VERSION 3.22)
project(MusicPlayer VERSION 1.2.0 LANGUAGES C CXX)
set(MP_VERSION "${PROJECT_VERSION}" CACHE STRING "Version shown in the app and in packages")
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

option(MP_BUILD_TESTS "Build unit tests" ON)
option(MP_SANITIZE "Address and undefined behaviour sanitizers" OFF)
option(MP_TSAN "Thread sanitizer" OFF)
if(MP_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -g)
    add_link_options(-fsanitize=address,undefined)
elseif(MP_TSAN)
    add_compile_options(-fsanitize=thread -g)
    add_link_options(-fsanitize=thread)
endif()

# static third-party libraries prebuilt in the compiler image (see Dockerfile)
if(ANDROID)
    set(MP_DEPS_DEFAULT /opt/deps/android-${CMAKE_SYSTEM_PROCESSOR})
elseif(WIN32)
    set(MP_DEPS_DEFAULT /opt/deps/windows)
else()
    set(MP_DEPS_DEFAULT /opt/deps/linux)
endif()
set(MP_DEPS ${MP_DEPS_DEFAULT} CACHE PATH "Prefix with static SDL3 and FFmpeg")
set(MP_SQLITE_DIR /opt/deps/src/sqlite CACHE PATH "SQLite amalgamation")
list(APPEND CMAKE_PREFIX_PATH ${MP_DEPS})
list(APPEND CMAKE_FIND_ROOT_PATH ${MP_DEPS})

# everything static: C++ runtime included (glibc stays dynamic on Linux, as it must)
if(WIN32)
    add_link_options(-static)
elseif(NOT ANDROID AND NOT MP_SANITIZE AND NOT MP_TSAN)
    add_link_options(-static-libstdc++ -static-libgcc)
endif()

set(SDL3_DIR ${MP_DEPS}/lib/cmake/SDL3 CACHE PATH "SDL3 CMake package")
find_package(SDL3 CONFIG REQUIRED COMPONENTS SDL3-static)
find_package(Threads REQUIRED)

# FFmpeg, audio only
foreach(lib avformat avcodec swresample avutil)
    string(TOUPPER ${lib} MP_UPPER)
    find_library(MP_${MP_UPPER}_LIB NAMES ${lib} PATHS ${MP_DEPS}/lib NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH REQUIRED)
endforeach()
add_library(mp_ffmpeg INTERFACE)
target_include_directories(mp_ffmpeg SYSTEM INTERFACE ${MP_DEPS}/include)
# a group resolves the circular references between the static libraries
target_link_libraries(mp_ffmpeg INTERFACE
    -Wl,--start-group ${MP_AVFORMAT_LIB} ${MP_AVCODEC_LIB} ${MP_SWRESAMPLE_LIB} ${MP_AVUTIL_LIB} -Wl,--end-group Threads::Threads)
if(WIN32)
    target_link_libraries(mp_ffmpeg INTERFACE bcrypt ole32 user32)
elseif(ANDROID)
    target_link_libraries(mp_ffmpeg INTERFACE m)
else()
    target_link_libraries(mp_ffmpeg INTERFACE m atomic)
endif()

# SQLite amalgamation
add_library(mp_sqlite STATIC ${MP_SQLITE_DIR}/sqlite3.c)
if(MP_SANITIZE)
    target_compile_options(mp_sqlite PRIVATE -fno-sanitize=all) # gcc needs many minutes for it otherwise
endif()
target_include_directories(mp_sqlite SYSTEM PUBLIC ${MP_SQLITE_DIR})
target_compile_definitions(mp_sqlite PRIVATE SQLITE_THREADSAFE=1 SQLITE_OMIT_LOAD_EXTENSION SQLITE_DQS=0 SQLITE_DEFAULT_FOREIGN_KEYS=1)

# assets compiled into the binary
include(cmake/EmbedAssets.cmake)
file(GLOB_RECURSE MP_ASSET_FILES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/assets/*)
list(FILTER MP_ASSET_FILES EXCLUDE REGEX "\\.(txt|md)$")
mp_embed_assets(${CMAKE_CURRENT_BINARY_DIR}/assets.cpp ${CMAKE_CURRENT_SOURCE_DIR}/assets ${MP_ASSET_FILES})

# core: everything except the window (also used by the tests)
add_library(mp_core STATIC
    src/core/Util.cpp src/core/Log.cpp src/core/Tasks.cpp
    src/db/Database.cpp
    src/library/Text.cpp src/library/TagReader.cpp src/library/Scanner.cpp src/library/Library.cpp src/library/Playlists.cpp
    src/audio/Decoder.cpp src/audio/Engine.cpp src/audio/Output.cpp src/audio/PlayQueue.cpp src/audio/Player.cpp
    src/covers/Covers.cpp src/covers/StbImpl.cpp
    src/platform/MediaControls.cpp src/platform/Android.cpp
    src/app/Settings.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/assets.cpp)
target_include_directories(mp_core PUBLIC src)
target_include_directories(mp_core SYSTEM PUBLIC third_party/stb third_party)
set_source_files_properties(src/covers/StbImpl.cpp PROPERTIES COMPILE_OPTIONS -w)
target_link_libraries(mp_core PUBLIC SDL3::SDL3-static mp_ffmpeg mp_sqlite)
target_compile_definitions(mp_core PUBLIC MP_VERSION="${MP_VERSION}")
set(MP_WARNINGS -Wall -Wextra -Wpedantic -Wshadow -Wno-missing-field-initializers)
target_compile_options(mp_core PRIVATE ${MP_WARNINGS})
if(ANDROID)
    target_link_libraries(mp_core PUBLIC log)
elseif(NOT WIN32)
    # headers only, libdbus is opened at run time
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(MP_DBUS REQUIRED dbus-1)
    target_include_directories(mp_core SYSTEM PRIVATE ${MP_DBUS_INCLUDE_DIRS})
    target_link_libraries(mp_core PRIVATE ${CMAKE_DL_LIBS})
endif()

file(GLOB MP_APP_SOURCES CONFIGURE_DEPENDS src/app/*.cpp src/ui/*.cpp)
list(FILTER MP_APP_SOURCES EXCLUDE REGEX "app/Settings\\.cpp$")
if(ANDROID)
    # libmain.so, loaded by the Java activity
    add_library(music-player SHARED ${MP_APP_SOURCES})
    set_target_properties(music-player PROPERTIES OUTPUT_NAME main)
    find_library(MP_SDL_LIB NAMES SDL3 PATHS ${MP_DEPS}/lib NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH REQUIRED)
    # only Java calls SDL's entry points, the linker would drop them; 16 KB pages are needed by new phones;
    # the assembly of FFmpeg wants its symbols bound inside the library
    target_link_options(music-player PRIVATE -Wl,--whole-archive ${MP_SDL_LIB} -Wl,--no-whole-archive -Wl,-z,max-page-size=16384 -Wl,-Bsymbolic)
else()
    add_executable(music-player ${MP_APP_SOURCES})
endif()
target_include_directories(music-player SYSTEM PRIVATE third_party/nanosvg)
target_link_libraries(music-player PRIVATE mp_core)
target_compile_options(music-player PRIVATE ${MP_WARNINGS})
if(WIN32)
    set_target_properties(music-player PROPERTIES WIN32_EXECUTABLE ON)
    if(MP_WIN_RC)
        target_sources(music-player PRIVATE ${MP_WIN_RC}) # icon, generated by build.sh
    endif()
endif()

# build helper for icons (host only)
if(NOT CMAKE_CROSSCOMPILING)
    add_executable(mp-icongen tools/icongen.cpp)
    target_include_directories(mp-icongen PRIVATE third_party/nanosvg third_party/stb)
    target_compile_options(mp-icongen PRIVATE -w)
endif()

if(MP_BUILD_TESTS AND NOT CMAKE_CROSSCOMPILING)
    enable_testing()
    file(GLOB MP_TEST_SOURCES CONFIGURE_DEPENDS tests/*.cpp)
    add_executable(mp_tests ${MP_TEST_SOURCES})
    target_include_directories(mp_tests SYSTEM PRIVATE third_party/doctest)
    target_compile_definitions(mp_tests PRIVATE MP_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
    target_link_libraries(mp_tests PRIVATE mp_core)
    target_compile_options(mp_tests PRIVATE ${MP_WARNINGS})
    add_test(NAME unit COMMAND mp_tests)
endif()
