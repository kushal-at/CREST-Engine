set(PLATFORM_SOURCES
    platform_factory.cpp
    platform_headless.cpp
    platform_headless.hpp
)

if(WIN32)
    list(APPEND PLATFORM_SOURCES platform_win32.cpp)
endif()

add_library(matrix_platform STATIC ${PLATFORM_SOURCES})
add_library(Matrix::Platform ALIAS matrix_platform)

target_include_directories(matrix_platform
    PUBLIC
        "${PROJECT_SOURCE_DIR}/include"
)

target_link_libraries(matrix_platform
    PUBLIC
        matrix_core
        matrix_input
        matrix_build_options
)

if(WIN32)
    target_link_libraries(matrix_platform
        PRIVATE
            user32
            gdi32
            dwmapi
    )
endif()
