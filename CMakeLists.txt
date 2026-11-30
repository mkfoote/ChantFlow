cmake_minimum_required(VERSION 3.20)
project(CWordProcessor VERSION 0.1.0 LANGUAGES C CXX)

option(CWORD_BUILD_TESTS "Build the core engine tests" ON)
option(CWORD_BUILD_QT "Build the Qt desktop frontend when Qt 6 is available" ON)

add_library(cword_core STATIC
    core/src/cword.c
)
target_include_directories(cword_core PUBLIC core/include)
if(UNIX AND NOT APPLE)
    target_link_libraries(cword_core PUBLIC m)
endif()
target_compile_features(cword_core PUBLIC c_std_11)
set_target_properties(cword_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    target_compile_options(cword_core PRIVATE /W4)
else()
    target_compile_options(cword_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(CWORD_BUILD_TESTS)
    enable_testing()
    add_executable(cword_core_tests tests/core_tests.c)
    target_link_libraries(cword_core_tests PRIVATE cword_core)
    add_test(NAME cword_core_tests COMMAND cword_core_tests)
endif()

if(CWORD_BUILD_QT)
    find_package(Qt6 6.4 COMPONENTS Widgets QUIET)
    if(Qt6_FOUND)
        add_subdirectory(apps/qt)
    else()
        message(STATUS "Qt 6.4+ not found; skipping the Windows/Linux frontend")
    endif()
endif()
