cmake_minimum_required(VERSION 3.24)

project(CREST
    VERSION 0.1.0
    DESCRIPTION "CREST Game Engine - Complete 2D/3D Engine (powered by Matrix Core & 2D/3D Runtime)"
    LANGUAGES C CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(MATRIX_BUILD_TESTS "Build Matrix Engine C++ unit and integration tests" ON)
option(MATRIX_BUILD_EXAMPLES "Build Matrix Engine sample applications" ON)
option(MATRIX_BUILD_BENCHMARKS "Build Matrix Engine performance benchmarks" ON)
option(MATRIX_ENABLE_NETWORKING "Build optional Matrix networking module" ON)
option(MATRIX_WARNINGS_AS_ERRORS "Treat compiler warnings as errors for owned targets" ON)
option(MATRIX_ENABLE_ASAN "Enable AddressSanitizer when supported" OFF)
option(MATRIX_ENABLE_UBSAN "Enable UndefinedBehaviorSanitizer when supported" OFF)

# Keep DLLs and executables in predictable per-config output folders
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

# Internal warning & compile-options interface target (never leaks to third_party)
add_library(matrix_build_options INTERFACE)
target_compile_features(matrix_build_options INTERFACE cxx_std_20)

if(MSVC)
    target_compile_options(matrix_build_options INTERFACE
        /W4
        /permissive-
        /EHsc
        /Zc:__cplusplus
        /utf-8
    )
    if(MATRIX_WARNINGS_AS_ERRORS)
        target_compile_options(matrix_build_options INTERFACE /WX)
    endif()
    target_compile_definitions(matrix_build_options INTERFACE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
        UNICODE
        _UNICODE
    )
    if(MATRIX_ENABLE_ASAN)
        target_compile_options(matrix_build_options INTERFACE /fsanitize=address)
    endif()
else()
    target_compile_options(matrix_build_options INTERFACE
        -Wall
        -Wextra
        -Wpedantic
        -Wconversion
        -Wsign-conversion
    )
    if(MATRIX_WARNINGS_AS_ERRORS)
        target_compile_options(matrix_build_options INTERFACE -Werror)
    endif()
    if(MATRIX_ENABLE_ASAN)
        target_compile_options(matrix_build_options INTERFACE -fsanitize=address -fno-omit-frame-pointer)
        target_link_options(matrix_build_options INTERFACE -fsanitize=address)
    endif()
    if(MATRIX_ENABLE_UBSAN)
        target_compile_options(matrix_build_options INTERFACE -fsanitize=undefined -fno-omit-frame-pointer)
        target_link_options(matrix_build_options INTERFACE -fsanitize=undefined)
    endif()
endif()

# Subsystems (strict acyclic DAG)
add_subdirectory(engine/core)
add_subdirectory(engine/memory)
add_subdirectory(engine/jobs)
add_subdirectory(engine/input)
add_subdirectory(engine/platform)
add_subdirectory(engine/renderer)
add_subdirectory(engine/renderer2d)
add_subdirectory(engine/renderer3d)
add_subdirectory(engine/ecs)
add_subdirectory(engine/scene)
add_subdirectory(engine/physics2d)
add_subdirectory(engine/physics3d)
add_subdirectory(engine/audio)
add_subdirectory(engine/sound)
add_subdirectory(engine/animation)
add_subdirectory(engine/tilemap)
add_subdirectory(engine/particles)
add_subdirectory(engine/frostcrest)
add_subdirectory(engine/ui)
add_subdirectory(engine/scripting)
add_subdirectory(engine/navigation)
add_subdirectory(engine/profiling)
add_subdirectory(engine/plugins)
if(MATRIX_ENABLE_NETWORKING)
    add_subdirectory(engine/networking)
endif()
add_subdirectory(engine/capi)
add_subdirectory(engine/player)

# Core Engine runtime orchestrator (depends cleanly on core, input, platform with no cycle)
add_library(matrix_runtime STATIC engine/core/engine.cpp)
add_library(Matrix::Runtime ALIAS matrix_runtime)
target_include_directories(matrix_runtime PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(matrix_runtime PUBLIC
    matrix_core
    matrix_input
    matrix_platform
    matrix_build_options
)

# Convenience interface target for C++ applications linking the engine runtime
add_library(matrix_engine INTERFACE)
add_library(Matrix::Engine ALIAS matrix_engine)
target_link_libraries(matrix_engine INTERFACE
    matrix_runtime
    matrix_core
    matrix_input
    matrix_platform
)

if(MATRIX_BUILD_EXAMPLES)
    add_subdirectory(examples/basic_window)
    add_subdirectory(examples/physics_sandbox)
    add_subdirectory(examples/ui_showcase)
    add_subdirectory(examples/horizon_city)
    add_subdirectory(examples/polygon_drive)
endif()

if(MATRIX_BUILD_BENCHMARKS)
    add_subdirectory(benchmarks)
endif()

if(MATRIX_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

# Install & CPack Packaging Rules
if(NOT ANDROID)
    include(GNUInstallDirs)
    install(DIRECTORY include/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
    install(FILES README.md LICENSE DESTINATION "${CMAKE_INSTALL_DOCDIR}")
    if(TARGET matrix_capi)
        install(TARGETS matrix_capi
            RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
            LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
            ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        )
    endif()
    if(TARGET matrix_player)
        install(TARGETS matrix_player RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
    endif()
    if(TARGET crest_horizon_city)
        install(TARGETS crest_horizon_city RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
        install(FILES
            examples/horizon_city/horizon_hud.matrixpack
            DESTINATION "${CMAKE_INSTALL_BINDIR}"
        )
    endif()
    foreach(_sample IN ITEMS
        matrix_basic_window
        matrix_sample_physics_sandbox
        matrix_sample_ui_showcase
    )
        if(TARGET ${_sample})
            install(TARGETS ${_sample} RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
        endif()
    endforeach()

    set(CPACK_PACKAGE_NAME "CREST")
    set(CPACK_PACKAGE_VENDOR "CREST Engine Contributors")
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "CREST Engine - Modular 2D/3D Game Engine (Matrix C/C++ Core + Rust Studio)")
    set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
    set(CPACK_PACKAGE_VERSION_MAJOR "${PROJECT_VERSION_MAJOR}")
    set(CPACK_PACKAGE_VERSION_MINOR "${PROJECT_VERSION_MINOR}")
    set(CPACK_PACKAGE_VERSION_PATCH "${PROJECT_VERSION_PATCH}")
    set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
    set(CPACK_RESOURCE_FILE_README "${CMAKE_CURRENT_SOURCE_DIR}/README.md")
    set(CPACK_PACKAGE_INSTALL_DIRECTORY "CREST")
    set(CPACK_DEBIAN_PACKAGE_MAINTAINER "kushal-at <noreply@github.com>")
    if(NOT CMAKE_CROSSCOMPILING)
        set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
    else()
        set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS OFF)
    endif()
    set(CPACK_RPM_PACKAGE_LICENSE "MIT")
    include(CPack)
endif()
