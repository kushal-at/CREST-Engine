add_library(matrix_navigation STATIC
    navigation.cpp
)
add_library(Matrix::Navigation ALIAS matrix_navigation)

target_include_directories(matrix_navigation
    PUBLIC
        "${PROJECT_SOURCE_DIR}/include"
)

target_link_libraries(matrix_navigation
    PUBLIC
        matrix_core
        matrix_renderer2d
        matrix_build_options
)
