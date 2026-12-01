add_library(matrix_physics3d STATIC
    physics3d.cpp
)
add_library(Matrix::Physics3D ALIAS matrix_physics3d)

target_include_directories(matrix_physics3d
    PUBLIC
        "${PROJECT_SOURCE_DIR}/include"
)

target_link_libraries(matrix_physics3d
    PUBLIC
        matrix_core
        matrix_scene
        matrix_renderer3d
        matrix_build_options
)
