add_library(matrix_renderer3d STATIC
    mesh.cpp
    renderer3d.cpp
    skeleton3d.cpp
)
add_library(Matrix::Renderer3D ALIAS matrix_renderer3d)

target_include_directories(matrix_renderer3d
    PUBLIC
        "${PROJECT_SOURCE_DIR}/include"
)

target_link_libraries(matrix_renderer3d
    PUBLIC
        matrix_core
        matrix_renderer
        matrix_renderer2d
        matrix_build_options
)
