add_library(matrix_renderer2d STATIC
    lighting2d.cpp
    renderer2d.cpp
    texture.cpp
)

add_library(Matrix::Renderer2D ALIAS matrix_renderer2d)

target_include_directories(matrix_renderer2d
    PUBLIC
        "${PROJECT_SOURCE_DIR}/include"
)

target_link_libraries(matrix_renderer2d
    PUBLIC
        matrix_core
        matrix_renderer
        matrix_build_options
)
