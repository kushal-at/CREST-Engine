add_library(matrix_animation STATIC
    animation.cpp
)
add_library(Matrix::Animation ALIAS matrix_animation)

target_include_directories(matrix_animation
    PUBLIC
        "${PROJECT_SOURCE_DIR}/include"
)

target_link_libraries(matrix_animation
    PUBLIC
        matrix_core
        matrix_renderer2d
        matrix_build_options
)
