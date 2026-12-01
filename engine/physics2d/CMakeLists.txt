add_library(matrix_physics2d STATIC
    physics2d.cpp
)
add_library(Matrix::Physics2D ALIAS matrix_physics2d)

target_include_directories(matrix_physics2d
    PUBLIC
        "${PROJECT_SOURCE_DIR}/include"
)

target_link_libraries(matrix_physics2d
    PUBLIC
        matrix_core
        matrix_navigation
        matrix_scene
        matrix_renderer2d
        matrix_build_options
)
