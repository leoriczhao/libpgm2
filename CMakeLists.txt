cmake_minimum_required(VERSION 3.20)
project(libpgm2 LANGUAGES C CXX ASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(LIBPGM2_BUILD_TESTS "Build C++ unit and benchmark executables" ON)

if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/dynarmic/CMakeLists.txt")
    message(FATAL_ERROR
        "third_party/dynarmic not found. Run ./scripts/fetch_dynarmic.sh first."
    )
endif()

find_package(ZLIB REQUIRED)
find_package(Threads REQUIRED)

set(DYNARMIC_FRONTENDS "A32" CACHE STRING "" FORCE)
set(DYNARMIC_TESTS OFF CACHE BOOL "" FORCE)
set(DYNARMIC_USE_BUNDLED_EXTERNALS ON CACHE BOOL "" FORCE)
set(DYNARMIC_WARNINGS_AS_ERRORS OFF CACHE BOOL "" FORCE)
set(DYNARMIC_USE_PRECOMPILED_HEADERS OFF CACHE BOOL "" FORCE)

add_subdirectory(third_party/dynarmic EXCLUDE_FROM_ALL)

add_library(pgm2_core STATIC
    src/igs036_crypt.cpp
    src/rom_loader.cpp
    src/arm_aic.cpp
    src/arm_cp15.cpp
    src/pgm2_bus.cpp
    src/pgm2_machine.cpp
    src/sta_loader.cpp
    src/pgm2_video.cpp
    src/orleg2_bridge.cpp
    src/pgm2_vec_pool.cpp
)

target_include_directories(pgm2_core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(pgm2_core
    PUBLIC
        dynarmic
        mcl
        fmt::fmt
        ZLIB::ZLIB
        Threads::Threads
)

target_compile_options(pgm2_core PRIVATE -Wall -Wextra -Wno-unused-parameter)

add_library(pgm2_capi SHARED
    src/c_api.cpp
)
target_link_libraries(pgm2_capi PRIVATE pgm2_core)
set_target_properties(pgm2_capi PROPERTIES OUTPUT_NAME "pgm2_capi")
target_compile_options(pgm2_capi PRIVATE -Wall -Wextra)

if(LIBPGM2_BUILD_TESTS)
    include(CTest)

    add_executable(test_unit tests/test_unit.cpp)
    target_link_libraries(test_unit PRIVATE pgm2_core)
    target_compile_options(test_unit PRIVATE -Wall -Wextra)
    add_test(NAME pgm2_unit COMMAND test_unit)

    add_executable(test_boot tests/test_boot.cpp)
    target_link_libraries(test_boot PRIVATE pgm2_core)
    target_compile_options(test_boot PRIVATE -Wall -Wextra)

    add_executable(test_combat_diff tests/test_combat_diff.cpp)
    target_link_libraries(test_combat_diff PRIVATE pgm2_core)
    target_compile_options(test_combat_diff PRIVATE -Wall -Wextra)
endif()
